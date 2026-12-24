/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Disks: what is on a disk, as a cake (lib/w_cake.c) with a list beside it.
 *
 *   the disks     each mounted one, how full; the one you pick is counted (../dusage.c) while this
 *                 page is open, the cake growing with it. Counted once, it's kept until slynxsys
 *                 closes; Count again does it anew
 *   by kind       the first cake: home, models, games, programs and the system, other; greys: what
 *                 couldn't be read, what ext4 keeps for root, free. A click on one: it sticks out and the
 *                 things of that kind lie around it, the list shows them
 *   folders       a click on one of those: that folder, its things as the cake; the same there. The
 *                 middle (or Back) goes out again. The Folders button: the whole disk that way
 *   Last used     when something in it was last read or written; a Steam game: last played
 *   a warning     when a disk gets full: slynx-power gives it (disks: warn)
 *
 * slynxsys --page system/disks/PATH opens at that folder (millerSX: Disk usage). Nothing is
 * deleted here. */
#define _GNU_SOURCE
#include "../sys.h"
#include "../dusage.h"
#include "../llama.h"
#include "sysinfo.h"
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define EVERY_MS 600                /* the cake while it's counting */
#define MOST_SLICES 40
#define MOST_AROUND 48
#define MOST_ROWS 400

typedef struct {
    int kind;                       /* DU_*, or -1 */
    DuNode *node;                   /* or NULL */
} Thing;

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *disks, *where, *back, *how, *again, *cake, *list;
    HwMount m[HW_MOUNTS];
    int nm, cur;
    char home[PATH_MAX], models[1024], want[PATH_MAX];
    int folders;                    /* the Folders button: the disk's top as folders, not by kind */
    DuNode *at;                     /* the folder shown; the root: the disk */
    Thing open;                     /* the slice that sticks out (neither: none) */
    DuNode *came_in;                /* the folder a kind's things led to, and that kind: the way back */
    int came_from;
    Thing slice[MOST_SLICES + MOST_AROUND + 8];
    int n_slices;
    Thing row[MOST_ROWS];
    int row_slice[MOST_ROWS];       /* its slice in the cake, -1 none of its own */
    int n_rows;
    int ticking;
} P;

/* the disk counted last: it stays when you look at another page */
static Du *DU;
static char DU_DIR[1024];

static const char *const KIND[DU_KINDS] = { N_("Home"), N_("Models"), N_("Games"), N_("Programs and system"), N_("Other") };

static const int KIND_COLOR[DU_KINDS] = { 2, 0, 1, 3, 4 };     /* always the same one (lib/w_cake.c) */

static void show(void);

static void size_text(char *out, size_t n, long long bytes)
{
    const char *unit[] = { _("KB"), _("MB"), _("GB"), _("TB") };
    double v = (double) bytes / 1024;
    int u = 0;
    while (v >= 1000 && u < 3)
        v /= 1024, u++;
    snprintf(out, n, v < 10 && u ? "%.1f %s" : "%.0f %s", v, unit[u]);
}

static void used_text(char *out, size_t n, time_t t)
{
    long days = t > 0 ? (long) ((time(NULL) - t) / 86400) : -1;
    if (days < 0)
        *out = 0;
    else if (days < 1)
        snprintf(out, n, "%s", _("today"));
    else if (days < 60)
        snprintf(out, n, ngettext("%ld day ago", "%ld days ago", (unsigned long) days), days);
    else if (days < 730)
        snprintf(out, n, ngettext("%ld month ago", "%ld months ago", (unsigned long) (days / 30)), days / 30);
    else
        snprintf(out, n, ngettext("%ld year ago", "%ld years ago", (unsigned long) (days / 365)), days / 365);
}

static int percent(const HwMount *m)        /* as df says it: of what you can use */
{
    long long all = m->used + m->free;
    return all > 0 ? (int) ((m->used * 100 + all - 1) / all) : 0;
}

static int warn_at(void)
{
    return sx_setting_int("disks", "warn", 90, 0, 99);
}

static int is_top(void)
{
    return DU && P.at == du_root(DU);
}

/* ---- the cake and the list ---- */
typedef struct {
    Thing t;
    char name[200];
    long long bytes;
    time_t used;
    int count;                      /* things in a kind */
} Row;

static int by_size(const void *a, const void *b)
{
    const Row *x = a, *y = b;
    return x->bytes < y->bytes ? 1 : x->bytes > y->bytes ? -1 : strcmp(x->name, y->name);
}

static int same(Thing a, Thing b)
{
    return a.kind == b.kind && a.node == b.node;
}

static int nothing(Thing a)
{
    return a.kind < 0 && !a.node;
}

static void node_row(Row *r, const DuNode *k, long long bytes)
{
    memset(r, 0, sizeof *r);
    r->t = (Thing) { -1, (DuNode *) k };
    if (k->rest)
        snprintf(r->name, sizeof r->name, ngettext("%lld smaller file", "%lld smaller files", (unsigned long) k->files),
                 k->files);
    else
        snprintf(r->name, sizeof r->name, "%.190s%s", k->name, k->dir ? "/" : "");
    r->bytes = bytes;
    r->used = k->used;
}

/* a folder's things as rows, biggest first; malloc'd */
static Row *node_rows(const DuNode *n, int *count)
{
    int c = 0;
    for (const DuNode *k = n->kids; k; k = k->next)
        c++;
    Row *v = calloc((size_t) c + 1, sizeof *v);
    *count = 0;
    for (const DuNode *k = n->kids; v && k; k = k->next)
        if (k->bytes > 0)
            node_row(&v[(*count)++], k, k->bytes);
    if (v && *count)
        qsort(v, (size_t) *count, sizeof *v, by_size);
    return v;
}

static int SLICES;
static SxSlice CAKE[MOST_SLICES + MOST_AROUND + 8];
static char NOTE[MOST_SLICES + MOST_AROUND + 8][40];

static int slice(const char *name, long long bytes, int kind, int color, int inner, Thing t)
{
    if (SLICES >= MOST_SLICES + MOST_AROUND + 8)
        return -1;
    int i = SLICES++;
    size_text(NOTE[i], sizeof NOTE[0], bytes);
    CAKE[i] = (SxSlice) { .name = name, .note = NOTE[i], .size = (double) bytes, .kind = kind, .color = color, .inner = inner };
    P.slice[i] = t;
    return i;
}

/* rows as slices: the bigger ones each, the rest together (its name into left). Row i's slice: where[i] */
static void slices_of(const Row *v, int n, long long whole, int most, int inner, int *where, char *left, size_t leftn)
{
    long long sum = 0;
    int small = 0, made = 0;
    for (int i = 0; i < n; i++) {
        where[i] = -1;
        if (made < most && v[i].bytes >= whole / 150)
            where[i] = slice(v[i].name, v[i].bytes, SX_SLICE_THING, -1, inner, v[i].t), made++;
        else
            sum += v[i].bytes, small++;
    }
    if (small && sum > whole / 400) {
        snprintf(left, leftn, ngettext("%d smaller one", "%d smaller ones", (unsigned long) small), small);
        int i = slice(left, sum, SX_SLICE_SMALL, -1, inner, (Thing) { -1, NULL });
        for (int k = 0; k < n; k++)
            if (where[k] < 0)
                where[k] = i;
    }
}

/* opened for a folder the count hasn't reached yet: its name, never the whole disk in its place */
static void show_wanted(void)
{
    char line[PATH_MAX + 200];
    const char *name = strrchr(P.want, '/');
    du_lock(DU);
    long long files = du_files(DU);
    du_unlock(DU);
    P.n_rows = 0;
    SLICES = 0;
    sx_cake_set(P.cake, CAKE, 0, "…", name && name[1] ? name + 1 : P.want, 0);
    sx_list_set_items(P.list, NULL, 0, -1);
    snprintf(line, sizeof line, ngettext("%s   ·   counting …  %lld file", "%s   ·   counting …  %lld files",
                                         (unsigned long) files), P.want, files);
    sx_label_set(P.where, line);
    sx_widget_disable(P.back, 1);
    sx_button_set_text(P.how, P.folders ? _("By kind") : _("Folders"));
    sx_window_relayout(form_window(P.form));
}

static void show(void)
{
    if (!sys_form_is(P.form, P.token) || !DU || P.cur < 0)
        return;
    if (*P.want) {                  /* tick empties it: the folder is there, or everything is counted */
        show_wanted();
        return;
    }
    HwMount *m = &P.m[P.cur];
    static char text[MOST_ROWS][420];
    const char *rows[MOST_ROWS];
    char left[2][80], path[PATH_MAX + 80], line[PATH_MAX + 200], big[48], small[140], a[40], b[40];
    Row *v = NULL, *in = NULL;
    int n = 0, n_in = 0, open = -1;
    P.n_rows = 0;
    SLICES = 0;
    du_lock(DU);
    du_keep(DU, P.at);
    if (P.open.node && !du_has(DU, P.open.node))
        P.open = (Thing) { -1, NULL };
    DuNode *root = du_root(DU);
    int top = P.at == root, kinds = top && !P.folders, done = du_done(DU);
    long long whole = top ? m->size : P.at->bytes;
    int *where = NULL;

    if (kinds) {                    /* home, models, games …, and what is in the open one */
        int ni = 0;
        DuItem *it = du_kinds(DU, P.home, P.models, &ni);
        v = calloc(DU_KINDS, sizeof *v);
        in = calloc((size_t) ni + 1, sizeof *in);
        for (int k = 0; v && k < DU_KINDS; k++) {
            Row r = { .t = { k, NULL } };
            snprintf(r.name, sizeof r.name, "%s", _(KIND[k]));
            for (int i = 0; i < ni; i++)
                if (it[i].kind == k) {
                    r.bytes += it[i].bytes;
                    r.count++;
                    if (it[i].node->used > r.used)
                        r.used = it[i].node->used;
                    if (in && P.open.kind == k) {
                        node_row(&in[n_in], it[i].node, it[i].bytes);
                        n_in++;
                    }
                }
            if (r.bytes > 0)
                v[n++] = r;
        }
        free(it);
        where = calloc((size_t) (n > n_in ? n : n_in) + 1, sizeof *where);
        for (int i = 0; where && i < n; i++) {
            where[i] = slice(v[i].name, v[i].bytes, SX_SLICE_THING, KIND_COLOR[v[i].t.kind], -1, v[i].t);
            if (same(v[i].t, P.open))
                open = where[i];
        }
    } else {
        v = node_rows(P.at, &n);
        where = calloc((size_t) n + 1, sizeof *where);
        if (v && where)
            slices_of(v, n, whole, MOST_SLICES, -1, where, left[0], sizeof left[0]);
        for (int i = 0; i < SLICES; i++)
            if (!nothing(P.open) && same(P.slice[i], P.open))
                open = i;
        if (open >= 0 && P.open.node && P.open.node->dir)
            in = node_rows(P.open.node, &n_in);
    }
    if (top) {                      /* the rest of the disk, in greys */
        long long missing = m->used - root->bytes, kept = m->size - m->used - m->free;
        Thing no = { -1, NULL };
        if (missing > m->size / 200)
            slice(done ? _("Not readable without root") : _("Still counting …"), missing, SX_SLICE_KEPT, -1, -1, no);
        if (kept > m->size / 200)
            slice(_("Reserved for root"), kept, SX_SLICE_KEPT, -1, -1, no);
        slice(_("Free"), m->free, SX_SLICE_FREE, -1, -1, no);
    }
    const Row *shown = v;
    int n_shown = n;
    if (open >= 0 && in && n_in) {  /* what is in it, around it; the list shows those */
        int *w2 = calloc((size_t) n_in + 1, sizeof *w2);
        if (w2) {
            slices_of(in, n_in, (long long) (CAKE[open].size / 2), MOST_AROUND, open, w2, left[1], sizeof left[1]);
            free(where);
            where = w2;
            shown = in;
            n_shown = n_in;
        }
    }
    if (top) {
        size_text(a, sizeof a, m->used);
        size_text(b, sizeof b, m->size);
        snprintf(big, sizeof big, _("%d %% full"), percent(m));
        snprintf(small, sizeof small, _("%s of %s"), a, b);
    } else {
        size_text(big, sizeof big, P.at->bytes);
        snprintf(small, sizeof small, "%.130s", P.at->name);
    }
    sx_cake_set(P.cake, CAKE, SLICES, big, small, top && warn_at() && percent(m) >= warn_at());

    for (int i = 0; shown && where && i < n_shown && P.n_rows < MOST_ROWS; i++) {
        const Row *r = &shown[i];
        char used[64], many[64] = "";
        size_text(a, sizeof a, r->bytes);
        used_text(used, sizeof used, r->used);
        if (r->t.kind >= 0)         /* a kind: how many things, no date (something in it is always new) */
            snprintf(used, sizeof used, "%s", ""),
            snprintf(many, sizeof many, ngettext("%d item", "%d items", (unsigned long) r->count), r->count);
        snprintf(text[P.n_rows], sizeof text[0], "%s\t%s\t%s", r->name, a, r->t.kind >= 0 ? many : used);
        rows[P.n_rows] = text[P.n_rows];
        P.row[P.n_rows] = r->t;
        P.row_slice[P.n_rows] = where[i];
        P.n_rows++;
    }
    du_path(DU, P.at, path, sizeof path);
    long long files = du_files(DU);
    time_t when = du_when(DU);
    du_unlock(DU);

    sx_list_set_items(P.list, rows, P.n_rows, -1);
    static const char *const ICON[] = { "folder-open" };
    const char *tip[] = { _("Open folder") };
    for (int i = 0; i < P.n_rows; i++) {
        XRenderColor c;
        if (sx_cake_color(P.cake, P.row_slice[i], &c))
            sx_list_row_tint(P.list, i, &c, 1);
        if (P.row[i].node)
            sx_list_row_actions(P.list, i, ICON, tip, 1);
    }
    free(where);
    free(v);
    free(in);

    if (!done) {
        snprintf(line, sizeof line, ngettext("%s   ·   counting …  %lld file", "%s   ·   counting …  %lld files",
                                             (unsigned long) files), path, files);
    } else {
        char at[32];
        struct tm tm;
        localtime_r(&when, &tm);
        strftime(at, sizeof at, "%H:%M", &tm);
        snprintf(line, sizeof line, ngettext("%s   ·   %lld file, counted at %s", "%s   ·   %lld files, counted at %s",
                                             (unsigned long) files), path, files, at);
    }
    sx_label_set(P.where, line);
    sx_widget_disable(P.back, top && nothing(P.open));
    sx_button_set_text(P.how, P.folders ? _("By kind") : _("Folders"));
    sx_window_relayout(form_window(P.form));
}

static void tick(SysForm *f)
{
    P.ticking = 0;
    int done = 1;
    if (DU) {
        du_lock(DU);
        done = du_done(DU);
        if (*P.want) {                  /* opened for a folder: there as soon as it's counted that far */
            char is[PATH_MAX];
            DuNode *n = du_find(DU, P.want);
            du_path(DU, n, is, sizeof is);
            if (done || !strcmp(is, P.want)) {
                P.at = n;
                *P.want = 0;
            }
        }
        du_unlock(DU);
    }
    show();
    if (!done && !P.ticking) {
        P.ticking = 1;
        form_after(f, EVERY_MS, tick);
    }
}

static void go_to(DuNode *n)
{
    P.at = n;
    P.open = (Thing) { -1, NULL };
    *P.want = 0;
    show();
}

static void count(int again)
{
    const char *dir = P.m[P.cur].dir;
    if (again || !DU || strcmp(DU_DIR, dir)) {
        du_stop(DU);
        DU = du_start(dir);
        snprintf(DU_DIR, sizeof DU_DIR, "%s", dir);
    }
    if (!DU) {
        sys_status(_("Couldn't start counting."));
        return;
    }
    P.at = du_root(DU);
    P.open = (Thing) { -1, NULL };
    P.came_in = NULL;
    if (!P.ticking)
        tick(P.form);
}

/* ---- the mouse ---- */
static void back(void)
{
    if (!nothing(P.open))
        go_to(P.at);
    else if (DU && !is_top() && P.at == P.came_in) {
        go_to(du_root(DU));             /* to the games, the models … again, not up through the folders */
        P.open = (Thing) { P.came_from, NULL };
        show();
    } else if (DU && !is_top()) {
        go_to(P.at->parent);
    }
}

/* one of the things, clicked: it opens (sticks out), open already or in the open one: in there */
static void enter(Thing t, int around)
{
    if (nothing(t) || !DU)
        return;
    int closed_one = !around && !same(t, P.open);
    DuNode *n = t.node;
    du_lock(DU);
    int there = !n || du_has(DU, n), opens = t.kind >= 0 || (there && closed_one && n->dir && n->kids);
    while (there && n && n->parent && (!n->dir || !n->kids))    /* a file: the folder it's in */
        n = n->parent;
    du_unlock(DU);
    if (!there)
        return;
    if (opens) {
        P.open = same(t, P.open) ? (Thing) { -1, NULL } : t;
        show();
        return;
    }
    if (around && P.open.kind >= 0)
        P.came_in = n, P.came_from = P.open.kind;
    if (n != P.at || around)
        go_to(n);
}

static void on_cake(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_cake_clicked(w);
    if (i < 0)
        back();
    else if (i < SLICES)
        enter(P.slice[i], CAKE[i].inner >= 0);
}

static void on_hover(SxWidget *w, int i, void *data)
{
    (void) w; (void) data;
    int row = -1;
    for (int k = 0; i >= 0 && i < SLICES && k < P.n_rows && row < 0; k++)
        if (!nothing(P.slice[i]) && same(P.row[k], P.slice[i]))
            row = k;
    sx_list_set(P.list, row);
}

static void on_row(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    sx_cake_light(P.cake, i >= 0 && i < P.n_rows ? P.row_slice[i] : -1);
}

static void on_row_open(SxWidget *w, int i, void *data)
{
    (void) w; (void) data;
    if (i >= 0 && i < P.n_rows)
        enter(P.row[i], !nothing(P.open));
}

static void on_row_icon(SxWidget *w, int i, int act, void *data)
{
    (void) w; (void) act; (void) data;
    if (i < 0 || i >= P.n_rows || !P.row[i].node || !DU)
        return;
    char path[PATH_MAX];
    const DuNode *n = P.row[i].node;
    du_lock(DU);
    int there = du_has(DU, n);
    if (there)
        du_path(DU, n->dir ? n : n->parent, path, sizeof path);
    du_unlock(DU);
    if (there)
        sys_open_folder(path);
}

static void on_button(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.back) {
        back();
    } else if (w == P.again) {
        P.nm = hw_mounts(P.m, HW_MOUNTS);
        count(1);
    } else {
        P.folders = !P.folders;
        P.came_in = NULL;
        if (DU)
            go_to(du_root(DU));
    }
}

static void disks_fill(void)
{
    static char text[HW_MOUNTS][1300];
    const char *rows[HW_MOUNTS];
    for (int i = 0; i < P.nm; i++) {
        char u[40], s[40], f[40], full[64];
        size_text(u, sizeof u, P.m[i].used);
        size_text(s, sizeof s, P.m[i].size);
        size_text(f, sizeof f, P.m[i].free);
        snprintf(full, sizeof full, _("%d %% full"), percent(&P.m[i]));
        /* TRANSLATORS: a list row (a disk): where it is, "87 % full", "773 GB of 938 GB", "118 GB free"; the
         * tabs separate its columns, keep them */
        snprintf(text[i], sizeof text[0], _("%s\t%s\t%s of %s\t%s free"), P.m[i].dir, full, u, s, f);
        rows[i] = text[i];
    }
    sx_list_set_items(P.disks, rows, P.nm, P.cur);
    for (int i = 0; i < P.nm; i++)
        if (warn_at() && percent(&P.m[i]) >= warn_at())
            sx_list_row_mark(P.disks, i, SX_MARK_WARN);
}

static void on_disk(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i < 0 || i >= P.nm || i == P.cur)
        return;
    P.cur = i;
    *P.want = 0;
    count(0);
}

/* ---- the page ---- */
static int under(const char *path, const char *dir)
{
    size_t l = strlen(dir);
    return !strncmp(path, dir, l) && (l == 1 || !path[l] || path[l] == '/');
}

static void gone(SysForm *f, void *data)
{
    (void) f; (void) data;
    if (DU) {
        du_lock(DU);
        int done = du_done(DU);
        du_unlock(DU);
        if (!done) {                    /* nobody looks: nothing counts on */
            du_stop(DU);
            DU = NULL;
        }
    }
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.cur = -1;
    P.open = (Thing) { -1, NULL };
    snprintf(P.home, sizeof P.home, "%s", getenv("HOME") ? getenv("HOME") : "");
    llama_models_dir(P.models, sizeof P.models);
    P.nm = hw_mounts(P.m, HW_MOUNTS);
    const char *want = sys_page_tab();
    size_t best = 0;
    if (want[0] == '/') {               /* the disk that folder is on: the mount nearest to it */
        snprintf(P.want, sizeof P.want, "%s", want);
        for (int i = 0; i < P.nm; i++)
            if (under(want, P.m[i].dir) && strlen(P.m[i].dir) > best)
                best = strlen(P.m[i].dir), P.cur = i;
    }
    for (int i = 0; i < P.nm && P.cur < 0; i++)     /* the one looked at last */
        if (DU && !strcmp(P.m[i].dir, DU_DIR))
            P.cur = i;
    for (int i = 0, most = -1; i < P.nm && (P.cur < 0 || most >= 0); i++)   /* else the fullest */
        if (percent(&P.m[i]) > most)
            most = percent(&P.m[i]), P.cur = i;

    form_full_width(f);
    form_column(f, FORM_TOP);
    P.disks = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.disks, on_disk, NULL);
    form_wide(f, P.disks);
    P.where = sx_label_new(win, "", SX_LABEL_DIM);
    P.back = sx_button_new(win, _("Back"), SX_BUTTON_NORMAL);
    P.how = sx_button_new(win, _("Folders"), SX_BUTTON_NORMAL);
    P.again = sx_button_new(win, _("Refresh"), SX_BUTTON_NORMAL);
    SxWidget *const b[] = { P.back, P.how, P.again };
    for (int i = 0; i < 3; i++)
        sx_widget_on_change(b[i], on_button, NULL);
    form_item(f, P.where, b, 3);
    form_column(f, 0);
    P.cake = sx_cake_new(win);
    sx_widget_on_change(P.cake, on_cake, NULL);
    sx_cake_on_hover(P.cake, on_hover, NULL);
    form_fill_down(f, P.cake, 225);
    static const char *const WARN[] = { "80", "90", "95", "0" };
    static const char *const WARN_NAMES[] = { N_("80 % full"), N_("90 % full"), N_("95 % full"), N_("never") };
    form_setting_dropdown(f, N_("Warn when a disk is"), "disks", "warn", WARN, WARN_NAMES, 4, "90");
    form_slynx_only(f);                 /* slynx-power warns */
    form_column(f, 1);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_list_keep_place(P.list, 1);
    sx_widget_on_change(P.list, on_row, NULL);
    sx_list_on_activate(P.list, on_row_open, NULL);
    sx_list_on_action(P.list, on_row_icon, NULL);
    form_fill(f, P.list, 225, 0);
    form_tip(f, _("Last access"));
    form_on_free(f, gone, NULL);
}

static void load(SysForm *f)
{
    form_theme_load(f);                 /* the warning's field */
    disks_fill();
    if (P.cur >= 0)
        count(0);
}

const SysPage page_disks = {
    .area = N_("System"), .name = N_("Disks"), .id = "system/disks",
    .words = "disk disks full space storage usage size big biggest folders cake free drive ssd games models",
    .about = "What is on your disks, and what you haven't used for a long time.",

    .build = build, .load = load, .apply = form_theme_apply,
};
