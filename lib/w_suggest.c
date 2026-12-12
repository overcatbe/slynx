/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Suggestions under a field: type a part of a word, the words that match show in a small list
 * right under the field, a click picks one. Words that start with what was typed come first, then
 * the ones that contain it. Typing a word out in full picks it too. From the keyboard (the window
 * hands its keys to sx_suggest_key first): ↓ ↑ through the list, Enter takes the one marked,
 * Escape closes the list.
 *
 * One SxSuggest (the words and the list) can serve several fields: the list moves to the field
 * being typed in. The fields must be live entries (sx_entry_live); attaching makes them so.
 *
 * Paths (sx_entry_paths): no fixed words, what's on disk. Type /home/mi/Do and the folder
 * /home/mi/ is read (once, until you type in another one): Documents/ and Downloads/ show, folders
 * with their / at the end. ~ is your home; hidden ones only once you type the dot. Tab fills in as
 * far as all of them agree (one left: that one), as a shell does; a folder picked shows what's in
 * it next. The field's own on_change stays Enter's (it isn't made live). A folder on a network
 * mount (NFS, SMB, sshfs …) is never read: a dead server can't freeze the window. */
#include "slynx.h"
#include <dirent.h>
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_HITS 64                     /* the list shows ten and scrolls */
#define MAX_NAMES 20000                 /* a folder's names read for paths, at most */
#define MAX_FIELDS 16

struct SxSuggest {
    SxWidget *list;
    char **words;
    int n;
    struct {
        SxWidget *entry;
        SxSuggestPicked picked;
        void *data;
        SxCallback was;             /* the field's own on_change before (a setting bound to it): */
        void *was_data;             /* still told, after the list's */
    } field[MAX_FIELDS];
    int n_fields;
    int active;                     /* the field the list is under, -1 none */
    char sep;                       /* sx_suggest_list: a list (To: a, b, …), only its last part counts */
    const char *hits[MAX_HITS];
    int n_hits;
    /* sx_entry_paths: what's on disk */
    int paths, dirs_only, off;          /* off: sx_entry_paths_on(…, 0), the field does other things now */
    SxWidget *path_entry;
    char dir_read[PATH_MAX];            /* the folder read last (as on disk: ~ made home), "" none */
    char **names;                       /* its names, a folder's with / at the end */
    int n_names;
    char *path_hits[MAX_HITS];          /* the lines shown: what was typed up to its last /, a name */
};

static void paths_typed(SxWidget *entry, void *data);

void sx_suggest_hide(SxSuggest *s)
{
    s->active = -1;
    sx_widget_show(s->list, 0);
}

/* for matching: a - counts as _ ("en-us" finds en_US, "my_server" my-server) */
static void norm(const char *in, char *out, size_t n)
{
    snprintf(out, n, "%s", in);
    for (char *p = out; *p; p++)
        if (*p == '-')
            *p = '_';
}

static void typed(SxWidget *entry, void *data)
{
    SxSuggest *s = data;
    int f = -1;
    for (int i = 0; i < s->n_fields; i++)
        if (s->field[i].entry == entry)
            f = i;
    if (f < 0)
        return;
    if (s->field[f].was)                /* the field's own handler first: a setting bound to it */
        s->field[f].was(entry, s->field[f].was_data);
    char t[256], w[512];                /* what was typed, and each word, both with - as _ */
    const char *typed_now = sx_entry_get(entry);
    if (s->sep) {                       /* a list: what comes after its last separator */
        const char *last = strrchr(typed_now, s->sep);
        if (last)
            typed_now = last + 1;
        while (*typed_now == ' ')
            typed_now++;
    }
    norm(typed_now, t, sizeof t);
    size_t tl = strlen(t);
    if (!tl) {
        sx_suggest_hide(s);
        return;
    }
    int n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < s->n && n < MAX_HITS; k++) {
            norm(s->words[k], w, sizeof w);
            int prefix = !strncasecmp(w, t, tl);
            if (pass == 0 ? prefix : !prefix && sx_fold_contains(w, t))
                s->hits[n++] = s->words[k];
        }
    int exact = -1;
    for (int k = 0; k < n; k++) {
        norm(s->hits[k], w, sizeof w);
        if (!strcasecmp(w, t))
            exact = k;
    }
    if (exact >= 0 && s->field[f].picked && !s->sep)
        s->field[f].picked(entry, s->hits[exact], s->field[f].data);
    if (!n || (n == 1 && exact == 0)) {
        sx_suggest_hide(s);
        return;
    }
    s->n_hits = n;
    sx_list_set_items(s->list, s->hits, n, -1);
    sx_list_floating(s->list, entry);
    s->active = f;
    sx_widget_show(s->list, 1);
    sx_widget_raise(s->list);       /* over everything, whenever the fields were made */
}

static void clicked(SxWidget *list, void *data)
{
    SxSuggest *s = data;
    int k = sx_list_get(list), f = s->active;
    if (f < 0 || k < 0)
        return;
    if (s->paths) {                     /* the path into the field; a folder: what's in it, next */
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s", s->hits[k]);
        sx_entry_set(s->path_entry, path);
        sx_suggest_hide(s);
        size_t pl = strlen(path);
        if (pl && path[pl - 1] == '/')
            paths_typed(s->path_entry, s);
        return;
    }
    char word[256];
    snprintf(word, sizeof word, "%s", s->hits[k]);
    if (s->sep) {                       /* a list: the last part becomes the word, then room for the next */
        const char *now = sx_entry_get(s->field[f].entry), *last = strrchr(now, s->sep);
        int keep = last ? (int) (last - now) + 1 : 0;
        size_t n = (size_t) keep + strlen(word) + 4;
        char *all = malloc(n);
        if (all) {
            snprintf(all, n, "%.*s%s%s%c ", keep, now, keep ? " " : "", word, s->sep);
            sx_entry_set(s->field[f].entry, all);
            free(all);
        }
    } else
        sx_entry_set(s->field[f].entry, word);
    sx_suggest_hide(s);
    if (s->field[f].was)                /* what was picked counts as typed (a bound setting) */
        s->field[f].was(s->field[f].entry, s->field[f].was_data);
    if (s->field[f].picked)
        s->field[f].picked(s->field[f].entry, word, s->field[f].data);
}

/* a key, while the list shows: ↓ ↑ mark a word, Enter takes the marked one, Escape closes the
 * list. 1: it was the list's (the window does nothing more with it) */
static int paths_tab(SxSuggest *s);

int sx_suggest_key(SxSuggest *s, KeySym ks)
{
    if (s && s->paths && s->off)
        return 0;
    if (s && s->paths && (ks == XK_Tab) && s->path_entry && s->path_entry->focus)
        return paths_tab(s);
    if (s && s->paths && (ks == XK_Return || ks == XK_KP_Enter) &&
        (s->active < 0 || !s->list->visible || sx_list_get(s->list) < 0)) {
        sx_suggest_hide(s);             /* Enter on what's typed: the field's (go there); the list goes */
        return 0;
    }
    if (!s || s->active < 0 || !s->list->visible || s->n_hits <= 0)
        return 0;
    int k = sx_list_get(s->list);
    if (ks == XK_Down || ks == XK_KP_Down) {
        sx_list_set(s->list, k < 0 ? 0 : k + 1 < s->n_hits ? k + 1 : k);
        return 1;
    }
    if (ks == XK_Up || ks == XK_KP_Up) {
        sx_list_set(s->list, k > 0 ? k - 1 : 0);
        return 1;
    }
    if ((ks == XK_Return || ks == XK_KP_Enter) && k >= 0) {
        clicked(s->list, s);            /* as a click: into the field, the list goes */
        return 1;
    }
    if (ks == XK_Escape) {
        sx_suggest_hide(s);
        return 1;
    }
    return 0;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(*(char *const *) a, *(char *const *) b);
}

SxSuggest *sx_suggest_new(SxWindow *win, const char *const *words, int n)
{
    SxSuggest *s = calloc(1, sizeof *s);
    s->words = calloc((size_t) n + 1, sizeof *s->words);
    for (int i = 0; i < n; i++)
        s->words[i] = strdup(words[i]);
    s->n = n;
    s->active = -1;
    s->list = sx_list_new(win, NULL, 0, -1);
    sx_list_floating(s->list, NULL);
    sx_widget_on_change(s->list, clicked, s);
    sx_widget_show(s->list, 0);
    return s;
}

/* the words; the list is a widget and goes with its window (or sx_widget_destroy) */
void sx_suggest_free(SxSuggest *s)
{
    if (!s)
        return;
    for (int i = 0; i < s->n; i++)
        free(s->words[i]);
    free(s->words);
    free(s);
}

void sx_suggest_attach(SxSuggest *s, SxWidget *entry, SxSuggestPicked picked, void *data)
{
    if (s->n_fields == MAX_FIELDS)
        return;
    s->field[s->n_fields].entry = entry;
    s->field[s->n_fields].picked = picked;
    s->field[s->n_fields].data = data;
    s->field[s->n_fields].was = entry->on_change;     /* kept, and still told */
    s->field[s->n_fields].was_data = entry->data;
    s->n_fields++;
    sx_entry_suggest(entry, s);         /* the field hands the list its keys */
    sx_entry_live(entry, 1);
    sx_widget_on_change(entry, typed, s);
}

/* every font family fontconfig knows: sorted, each once */
SxSuggest *sx_suggest_fonts(SxWindow *win)
{
    FcPattern *p = FcPatternCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, (char *) NULL);
    FcFontSet *fs = FcFontList(NULL, p, os);
    FcObjectSetDestroy(os);
    FcPatternDestroy(p);
    int n = 0;
    const char **names = calloc(fs ? (size_t) fs->nfont + 1 : 1, sizeof *names);
    for (int i = 0; fs && i < fs->nfont; i++) {
        FcChar8 *fam;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &fam) == FcResultMatch)
            names[n++] = (const char *) fam;
    }
    qsort(names, (size_t) n, sizeof *names, by_name);
    int k = 0;
    for (int i = 0; i < n; i++)
        if (!k || strcasecmp(names[k - 1], names[i]))
            names[k++] = names[i];
    SxSuggest *s = sx_suggest_new(win, names, k);      /* copies them, before the font set goes */
    free(names);
    if (fs)
        FcFontSetDestroy(fs);
    return s;
}

/* a list in the field (addresses: a, b, c): only the part after the last sep is matched, and a pick
 * replaces just that part and adds "sep " for the next */
void sx_suggest_list(SxSuggest *s, char sep)
{
    s->sep = sep;
}

/* ---- paths ---- */

/* the folder is on a network mount (from /proc/self/mounts, which never asks the mount itself) */
static int on_network(const char *dir)
{
    static const char *const NET[] = { "nfs", "nfs4", "cifs", "smb3", "smbfs", "fuse.sshfs", "fuse.rclone",
                                       "fuse.curlftpfs", "9p", "afs", "ceph", "glusterfs", "davfs", "fuse.davfs2" };
    FILE *f = fopen("/proc/self/mounts", "r");
    if (!f)
        return 0;
    char line[4096], best_type[64] = "";
    long best = -1;                     /* the longest mount point the folder is under: its type counts */
    while (fgets(line, sizeof line, f)) {
        char dev[1024], mnt[2048], type[64];
        if (sscanf(line, "%1023s %2047s %63s", dev, mnt, type) != 3)
            continue;
        char m[2048];                   /* \040 and the like: the bytes they stand for */
        size_t k = 0;
        for (const char *p = mnt; *p && k + 1 < sizeof m; p++) {
            if (p[0] == '\\' && p[1] >= '0' && p[1] <= '3' && p[2] >= '0' && p[2] <= '7' && p[3] >= '0' && p[3] <= '7') {
                m[k++] = (char) ((p[1] - '0') * 64 + (p[2] - '0') * 8 + (p[3] - '0'));
                p += 3;
            } else
                m[k++] = *p;
        }
        m[k] = 0;
        size_t ml = strlen(m);
        int under = !strcmp(m, "/") || (!strncmp(dir, m, ml) && (dir[ml] == '/' || !dir[ml]));
        if (under && (long) ml >= best) {   /* the same point again (mounted over): the last one */
            best = (long) ml;
            snprintf(best_type, sizeof best_type, "%s", type);
        }
    }
    fclose(f);
    for (size_t i = 0; i < sizeof NET / sizeof NET[0]; i++)
        if (!strcmp(best_type, NET[i]))
            return 1;
    return 0;
}

static int by_name_cs(const void *a, const void *b)
{
    int r = strcasecmp(*(char *const *) a, *(char *const *) b);
    return r ? r : strcmp(*(char *const *) a, *(char *const *) b);
}

static void names_free(SxSuggest *s)
{
    for (int i = 0; i < s->n_names; i++)
        free(s->names[i]);
    free(s->names);
    s->names = NULL;
    s->n_names = 0;
}

/* the folder's names, once (until another folder is typed) */
static void read_dir(SxSuggest *s, const char *dir)
{
    if (!strcmp(dir, s->dir_read))
        return;
    snprintf(s->dir_read, sizeof s->dir_read, "%s", dir);
    names_free(s);
    if (on_network(dir))
        return;
    DIR *d = opendir(dir);
    if (!d)
        return;
    int cap = 0;
    struct dirent *e;
    while ((e = readdir(d)) && s->n_names < MAX_NAMES) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        int is_dir = e->d_type == DT_DIR;
        if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) {   /* a link to a folder counts as one */
            char full[PATH_MAX];
            struct stat st;
            if (snprintf(full, sizeof full, "%s/%s", dir, e->d_name) < (int) sizeof full && stat(full, &st) == 0)
                is_dir = S_ISDIR(st.st_mode);
        }
        if (s->dirs_only && !is_dir)
            continue;
        if (s->n_names == cap) {
            char **nv = realloc(s->names, sizeof *nv * (size_t) (cap = cap ? cap * 2 : 64));
            if (!nv)
                break;
            s->names = nv;
        }
        size_t l = strlen(e->d_name);
        char *nm = malloc(l + 2);
        if (!nm)
            break;
        memcpy(nm, e->d_name, l);
        nm[l] = is_dir ? '/' : 0;
        nm[l + 1] = 0;
        s->names[s->n_names++] = nm;
    }
    closedir(d);
    if (s->n_names > 1)
        qsort(s->names, (size_t) s->n_names, sizeof *s->names, by_name_cs);
}

/* what was typed: the part up to its last / (as typed), the folder on disk, the name begun */
static int split_typed(const char *t, char *typed_dir, size_t tdn, char *dir, size_t dn, const char **part)
{
    const char *slash = strrchr(t, '/');
    if (!slash || !(t[0] == '/' || (t[0] == '~' && t[1] == '/')))
        return 0;                       /* only real paths: /… or ~/… */
    snprintf(typed_dir, tdn, "%.*s", (int) (slash - t + 1), t);
    if (t[0] == '~') {
        const char *home = getenv("HOME");
        snprintf(dir, dn, "%s%.*s", home ? home : "", (int) (slash - t), t + 1);
    } else {
        snprintf(dir, dn, "%.*s", (int) (slash - t), t);
    }
    if (!*dir)
        snprintf(dir, dn, "/");
    *part = slash + 1;
    return 1;
}

static void paths_typed(SxWidget *entry, void *data)
{
    SxSuggest *s = data;
    for (int i = 0; i < s->n_hits; i++) {
        free(s->path_hits[i]);
        s->path_hits[i] = NULL;
    }
    s->n_hits = 0;
    const char *t = sx_entry_get(entry), *part;
    char typed_dir[PATH_MAX], dir[PATH_MAX];
    if (s->off || !split_typed(t, typed_dir, sizeof typed_dir, dir, sizeof dir, &part)) {
        sx_suggest_hide(s);
        return;
    }
    read_dir(s, dir);
    size_t pl = strlen(part);
    int n = 0;
    for (int pass = 0; pass < 2; pass++)            /* as typed first, then any case */
        for (int k = 0; k < s->n_names && n < MAX_HITS; k++) {
            const char *nm = s->names[k];
            if (nm[0] == '.' && part[0] != '.')
                continue;                           /* hidden: only once the dot is typed */
            int cs = !strncmp(nm, part, pl);
            if (pass == 0 ? !cs : cs || strncasecmp(nm, part, pl))
                continue;
            size_t need = strlen(typed_dir) + strlen(nm) + 1;
            char *line = malloc(need);
            if (!line)
                break;
            snprintf(line, need, "%s%s", typed_dir, nm);
            s->path_hits[n++] = line;
        }
    for (int i = 0; i < n; i++)
        s->hits[i] = s->path_hits[i];
    s->n_hits = n;
    if (!n || (n == 1 && !strcmp(s->hits[0], t))) {
        sx_suggest_hide(s);
        return;
    }
    sx_list_set_items(s->list, s->hits, n, -1);
    sx_list_floating(s->list, entry);
    s->active = 0;
    sx_widget_show(s->list, 1);
    sx_widget_raise(s->list);
}

/* Tab: as far as every one shown agrees (one: all of it); 1 when it did something */
static int paths_tab(SxSuggest *s)
{
    paths_typed(s->path_entry, s);
    if (s->n_hits <= 0)
        return 0;                       /* nothing to fill in: Tab goes on to the next field */
    const char *t = sx_entry_get(s->path_entry);
    size_t common = strlen(s->hits[0]);
    for (int i = 1; i < s->n_hits; i++) {
        size_t k = 0;
        while (k < common && s->hits[i][k] == s->hits[0][k])
            k++;
        common = k;
    }
    if (common > strlen(t)) {
        char now[PATH_MAX];
        snprintf(now, sizeof now, "%.*s", (int) common, s->hits[0]);
        sx_entry_set(s->path_entry, now);
        paths_typed(s->path_entry, s);
    }
    return 1;
}

void sx_entry_paths_on(SxSuggest *s, int on)
{
    if (!s)
        return;
    s->off = !on;
    if (!on)
        sx_suggest_hide(s);
}

SxSuggest *sx_entry_paths(SxWidget *entry, int dirs_only)
{
    SxSuggest *s = sx_suggest_new(entry->win, NULL, 0);
    if (!s)
        return NULL;
    s->paths = 1;
    s->dirs_only = dirs_only;
    s->path_entry = entry;
    s->field[0].entry = entry;          /* the list's field (for where it shows, and leaving it) */
    s->n_fields = 1;
    sx_entry_suggest(entry, s);
    sx_entry_on_edit(entry, paths_typed, s);
    return s;
}
