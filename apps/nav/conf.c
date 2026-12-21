/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav's settings, ~/.config/slynx/nav.conf (written by slynxsys → Desktop → slynxnav):
 *
 *   [menu]
 *   shown=firefox.desktop;millerx.desktop;
 *   pinned=millerx.desktop;
 *   bottom=lock;[Tools];[Session];  (the menu's bottom, under a line, in order: rows, "[a category]";
 *   bottom-category=Tools;run;terminal;folder;file;      then each category: its name, then the same,
 *   bottom-category=Session;suspend;[Power];logout;      one inside another one level deep;
 *   bottom-category=Power;reboot;poweroff;hibernate;     a row named nowhere: on its own at the end.
 *                                                        Older: loose= / tools= / session=)
 *   [session]
 *   lock=auto
 *   show_lock=true
 *
 *   [categories]
 *   thunderbird.desktop=Mail        (your own category for a program, also a new one)
 *
 *   [category-icons]                (a category's own icon, chosen in slynxsys: a slynx icon's name)
 *   Mail=folder-documents
 *
 *   [layout]                        (the menu as sorted in slynxsys; when there, it's the menu)
 *   top=millerx.desktop;slynxterm.desktop;
 *   category=Games;steam.desktop;net.lutris.Lutris.desktop;
 *   category=Internet;firefox.desktop;
 *
 * Without the file: every program shown, the session actions on. */
#include "nav.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char FILE_READ[1024];

const char *conf_file(void)
{
    return FILE_READ;
}

/* "a;b;c;" -> a list ("\;" is a ; inside an item) */
static char **split(const char *v, int *n)
{
    int cap = 8;
    char **out = calloc(cap, sizeof *out);
    char buf[1024];
    size_t len = 0;
    *n = 0;
    for (const char *p = v;; p++) {
        if (*p == '\\' && p[1]) {
            if (len < sizeof buf - 1)
                buf[len++] = *++p;
            continue;
        }
        if (*p == ';' || !*p) {
            buf[len] = 0;
            if (len) {
                if (*n + 1 >= cap) {
                    cap *= 2;
                    out = realloc(out, cap * sizeof *out);
                }
                out[(*n)++] = strdup(buf);
            }
            len = 0;
            if (!*p)
                break;
            continue;
        }
        if (len < sizeof buf - 1)
            buf[len++] = *p;
    }
    out[*n] = NULL;
    return out;
}

static const char *ACTION_KEYS[N_ACTIONS] = { "lock", "suspend", "hibernate", "logout", "reboot", "poweroff" };

const char *const NAV_BOTTOM_KEY[N_BOTTOM] = { "run", "terminal", "folder", "file", "lock", "suspend",
                                                 "hibernate", "logout", "reboot", "poweroff" };
const char *const NAV_BOTTOM_LABEL[N_BOTTOM] = { N_("Run…"), N_("Open terminal here"), N_("Create folder…"),
                                                   N_("Create file…"), N_("Lock screen"), N_("Suspend"),
                                                   N_("Hibernate"), N_("Log out"), N_("Restart"), N_("Shut down") };

static void free_strings(char **v, int n)
{
    for (int i = 0; v && i < n; i++)
        free(v[i]);
    free(v);
}

/* ---- the menu's bottom: what nav.conf says, as rows (NavRow) ---- */
static int bottom_key(const char *s)
{
    for (int b = 0; b < N_BOTTOM; b++)
        if (!strcmp(s, NAV_BOTTOM_KEY[b]))
            return b;
    return -1;
}

static int bottom_cat(const NavCat *g, int ng, const char *s)     /* "[Tools]": its index, -1 */
{
    size_t l = strlen(s);
    if (l < 3 || s[0] != '[' || s[l - 1] != ']')
        return -1;
    for (int j = 0; j < ng; j++)
        if (strlen(g[j].name) == l - 2 && !strncmp(g[j].name, s + 1, l - 2))
            return j;
    return -1;
}

static void bottom_row(Conf *c, int depth, int key, const char *name)
{
    NavRow *t = realloc(c->bottom, (size_t) (c->n_bottom + 1) * sizeof *t);
    if (!t)
        return;
    c->bottom = t;
    t[c->n_bottom].depth = depth;
    t[c->n_bottom].key = key;
    t[c->n_bottom].name = name ? strdup(name) : NULL;
    c->n_bottom++;
}

/* a list at depth: each row once; a category the first time it's named, two levels at most (one deeper: its rows
 * go into the one above) */
static void bottom_emit(Conf *c, const NavCat *g, int ng, char **v, int n, int depth, int *seen, int *used)
{
    for (int i = 0; i < n; i++) {
        int k = bottom_key(v[i]), j;
        if (k >= 0) {
            if (!seen[k]) {
                seen[k] = 1;
                bottom_row(c, depth, k, NULL);
            }
        } else if ((j = bottom_cat(g, ng, v[i])) >= 0 && !used[j]) {
            used[j] = 1;
            if (depth < 2) {
                bottom_row(c, depth, -1, g[j].name);
                bottom_emit(c, g, ng, g[j].ids, g[j].n, depth + 1, seen, used);
            } else {
                bottom_emit(c, g, ng, g[j].ids, g[j].n, depth, seen, used);
            }
        }
    }
}

static void list_add(char ***v, int *n, const char *s)
{
    char **t = realloc(*v, (size_t) (*n + 2) * sizeof *t);
    if (!t)
        return;
    *v = t;
    t[(*n)++] = strdup(s);
    t[*n] = NULL;
}

/* the rows from top (bottom=) and the categories (bottom-category=); without bottom=, the older way: loose, then
 * Tools and Session, each with its own rows and those named nowhere */
static void bottom_make(Conf *c, char **top, int n_top, NavCat *g, int ng, char **const old[3], const int n_old[3])
{
    /* the older way, or nothing said: the rows on their own (loose=), then Tools and Session */
    if (old[0] || old[1] || old[2] || n_top + ng == 0) {
        for (int j = 0; j < ng; j++) {
            free(g[j].name);
            free_strings(g[j].ids, g[j].n);
        }
        for (int i = 0; i < n_top; i++)
            free(top[i]);
        n_top = ng = 0;
        for (int i = 0; old[0] && i < n_old[0]; i++)
            list_add(&top, &n_top, old[0][i]);
        NavCat *t = realloc(g, 2 * sizeof *g);
        if (t) {
            g = t;
            for (int k = 0; k < 2; k++) {   /* Tools: Run … Create file; Session: Lock screen … Shut down */
                char ref[80];
                g[k].name = strdup(k ? _("Session") : _("Tools"));
                g[k].ids = NULL;
                g[k].n = 0;
                for (int i = 0; old[k + 1] && i < n_old[k + 1]; i++)
                    list_add(&g[k].ids, &g[k].n, old[k + 1][i]);
                for (int b = k ? BOTTOM_SESSION : 0; b < (k ? N_BOTTOM : BOTTOM_SESSION); b++) {
                    int there = 0;          /* named nowhere: into its own, at the end (as before) */
                    for (int l = 0; l < 3; l++)
                        for (int i = 0; old[l] && i < n_old[l]; i++)
                            there |= !strcmp(old[l][i], NAV_BOTTOM_KEY[b]);
                    if (!there)
                        list_add(&g[k].ids, &g[k].n, NAV_BOTTOM_KEY[b]);
                }
                snprintf(ref, sizeof ref, "[%s]", g[k].name);
                list_add(&top, &n_top, ref);
            }
            ng = 2;
        }
    }
    int seen[N_BOTTOM] = { 0 }, *used = calloc((size_t) ng + 1, sizeof *used);
    bottom_emit(c, g, ng, top, n_top, 0, seen, used);
    for (int j = 0; used && j < ng; j++)        /* a category named nowhere: on its own at the end */
        if (!used[j]) {
            char ref[80];
            snprintf(ref, sizeof ref, "[%s]", g[j].name);
            char *one[] = { ref };
            bottom_emit(c, g, ng, one, 1, 0, seen, used);
        }
    for (int b = 0; b < N_BOTTOM; b++)          /* a row named nowhere (a new one): on its own */
        if (!seen[b])
            bottom_row(c, 0, b, NULL);
    for (int i = c->n_bottom - 1; i >= 0; i--)  /* an empty category isn't one (from the end: inner first) */
        if (c->bottom[i].key < 0 && (i + 1 == c->n_bottom || c->bottom[i + 1].depth <= c->bottom[i].depth)) {
            free(c->bottom[i].name);
            memmove(&c->bottom[i], &c->bottom[i + 1], (size_t) (c->n_bottom - i - 1) * sizeof *c->bottom);
            c->n_bottom--;
        }
    free(used);
    for (int i = 0; i < n_top; i++)
        free(top[i]);
    free(top);
    for (int j = 0; j < ng; j++) {
        free(g[j].name);
        for (int i = 0; i < g[j].n; i++)
            free(g[j].ids[i]);
        free(g[j].ids);
    }
    free(g);
}

void conf_load(Conf *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < N_ACTIONS; i++) {
        c->cmd[i] = strdup("auto");
        c->show[i] = 1;
    }
    /* the bottom as read: its top list and categories; the older loose= / tools= / session= */
    char **btop = calloc(1, sizeof *btop), **old[3] = { NULL, NULL, NULL };
    int n_btop = 0, ng = 0, newer = 0, n_old[3] = { 0, 0, 0 };
    NavCat *g = NULL;
    sx_config_path("slynx/nav.conf", FILE_READ, sizeof FILE_READ);
    FILE *f = fopen(FILE_READ, "r");
    if (!f) {
        bottom_make(c, btop, n_btop, g, ng, old, n_old);   /* as it comes: Tools and Session */
        return;
    }
    /* every line whole, however long: the menu's programs are one line (shown=…, a category's in
     * [layout]); a fixed buffer cut it after about 160 and the rest was gone, on the next save too */
    char *line = NULL, group[256] = "";
    size_t line_cap = 0;
    int catcap = 0;
    while (getline(&line, &line_cap, f) != -1) {
        char *l = sx_trim(line);
        if (!*l || *l == '#')
            continue;
        if (*l == '[') {
            char *end = strchr(l, ']');
            if (end)
                *end = 0;
            snprintf(group, sizeof group, "%s", l + 1);
            continue;
        }
        char *eq = strchr(l, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *key = sx_trim(l), *val = sx_trim(eq + 1);
        if (!strcmp(group, "menu") && !strcmp(key, "shown")) {
            c->shown = split(val, &c->n_shown);
        } else if (!strcmp(group, "menu") && !strcmp(key, "pinned")) {
            c->pinned = split(val, &c->n_pinned);
        } else if (!strcmp(group, "menu") && !strcmp(key, "bottom")) {
            newer = 1;
            int n;
            char **v = split(val, &n);
            for (int i = 0; i < n; i++) {
                list_add(&btop, &n_btop, v[i]);
                free(v[i]);
            }
            free(v);
        } else if (!strcmp(group, "menu") && !strcmp(key, "bottom-category")) {
            int n;
            char **v = split(val, &n);
            NavCat *t = n > 0 ? realloc(g, (size_t) (ng + 1) * sizeof *g) : NULL;
            if (t) {                            /* its name, then its rows and categories */
                g = t;
                g[ng].name = v[0];
                g[ng].n = n - 1;
                g[ng].ids = calloc((size_t) n, sizeof *g[ng].ids);
                memcpy(g[ng].ids, v + 1, (size_t) (n - 1) * sizeof *g[ng].ids);
                ng++;
                free(v);
            } else {
                for (int i = 0; i < n; i++)
                    free(v[i]);
                free(v);
            }
        } else if (!strcmp(group, "menu") && (!strcmp(key, "loose") || !strcmp(key, "tools") ||
                                               !strcmp(key, "session"))) {
            int l = !strcmp(key, "loose") ? 0 : !strcmp(key, "tools") ? 1 : 2;     /* the older way */
            free_strings(old[l], n_old[l]);
            old[l] = split(val, &n_old[l]);
        } else if (!strcmp(group, "session")) {
            for (int i = 0; i < N_ACTIONS; i++) {
                char sk[32];
                snprintf(sk, sizeof sk, "show_%s", ACTION_KEYS[i]);
                if (!strcmp(key, ACTION_KEYS[i]) && *val) {
                    free(c->cmd[i]);
                    c->cmd[i] = strdup(val);
                } else if (!strcmp(key, sk)) {
                    c->show[i] = strcmp(val, "false") != 0;
                }
            }
        } else if (!strcmp(group, "categories") && *val) {
            if (c->n_cat + 1 >= catcap) {
                catcap = catcap ? 2 * catcap : 16;
                c->cat_id = realloc(c->cat_id, catcap * sizeof *c->cat_id);
                c->cat_name = realloc(c->cat_name, catcap * sizeof *c->cat_name);
            }
            c->cat_id[c->n_cat] = strdup(key);
            c->cat_name[c->n_cat] = strdup(val);
            c->n_cat++;
        } else if (!strcmp(group, "layout") && !strcmp(key, "top")) {
            c->has_layout = 1;
            c->top = split(val, &c->n_top);
        } else if (!strcmp(group, "layout") && !strcmp(key, "category")) {
            int n;
            char **v = split(val, &n);
            c->has_layout = 1;
            if (n > 0) {                        /* its name, then its programs */
                c->cats = realloc(c->cats, (size_t) (c->n_cats + 1) * sizeof *c->cats);
                NavCat *k = &c->cats[c->n_cats++];
                k->name = v[0];
                k->n = n - 1;
                k->ids = calloc((size_t) n, sizeof *k->ids);
                memcpy(k->ids, v + 1, (size_t) (n - 1) * sizeof *k->ids);
            }
            free(v);
        } else if (!strcmp(group, "category-icons") && *key && *val) {
            conf_set_cat_icon(c, key, val);
        }
    }
    free(line);
    fclose(f);
    if (newer)                                  /* bottom= is there: the older lines don't count */
        for (int l = 0; l < 3; l++) {
            free_strings(old[l], n_old[l]);
            old[l] = NULL;
            n_old[l] = 0;
        }
    bottom_make(c, btop, n_btop, g, ng, old, n_old);
    for (int l = 0; l < 3; l++)
        free_strings(old[l], n_old[l]);
}

int conf_is_shown(const Conf *c, const char *id)
{
    for (int i = 0; i < c->n_shown; i++)
        if (!strcmp(c->shown[i], id))
            return 1;
    return 0;
}

const char *conf_category(const Conf *c, const SxProgram *a)
{
    for (int i = 0; i < c->n_cat; i++)
        if (!strcmp(c->cat_id[i], a->id))
            return c->cat_name[i];
    return SX_CATEGORIES[a->cat];
}

/* a list as "a;b;c;" with ; inside an item written \; */
static void put_list(FILE *f, const char *key, char **v, int n)
{
    fprintf(f, "%s=", key);
    for (int i = 0; i < n; i++) {
        for (const char *p = v[i]; *p; p++) {
            if (*p == ';' || *p == '\\')
                fputc('\\', f);
            fputc(*p, f);
        }
        fputc(';', f);
    }
    fputc('\n', f);
}

const char *conf_cat_icon(const Conf *c, const char *cat)
{
    for (int i = 0; i < c->n_icon; i++)
        if (!strcmp(c->icon_cat[i], cat))
            return c->icon_name[i];
    return NULL;
}

void conf_set_cat_icon(Conf *c, const char *cat, const char *icon)
{
    for (int i = 0; i < c->n_icon; i++)
        if (!strcmp(c->icon_cat[i], cat)) {
            free(c->icon_name[i]);
            if (icon && *icon) {
                c->icon_name[i] = strdup(icon);
            } else {                    /* none: the line goes */
                free(c->icon_cat[i]);
                c->n_icon--;
                c->icon_cat[i] = c->icon_cat[c->n_icon];
                c->icon_name[i] = c->icon_name[c->n_icon];
            }
            return;
        }
    if (!icon || !*icon)
        return;
    c->icon_cat = realloc(c->icon_cat, (size_t) (c->n_icon + 1) * sizeof *c->icon_cat);
    c->icon_name = realloc(c->icon_name, (size_t) (c->n_icon + 1) * sizeof *c->icon_name);
    c->icon_cat[c->n_icon] = strdup(cat);
    c->icon_name[c->n_icon] = strdup(icon);
    c->n_icon++;
}

int conf_save(const Conf *c)
{
    char path[1024], tmp[1100];
    sx_config_path("slynx/nav.conf", path, sizeof path);
    sx_mkdirs_for(path, 0755);          /* a fresh ~/.config has no slynx folder yet */
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    static const char *KEYS[N_ACTIONS] = { "lock", "suspend", "hibernate", "logout", "reboot", "poweroff" };
    fprintf(f, "# slynxnav, the slynx menu (slynxsys → Desktop → slynxnav writes this)\n[menu]\n");
    put_list(f, "shown", c->shown, c->n_shown);
    put_list(f, "pinned", c->pinned, c->n_pinned);
    /* the bottom: its own rows and categories in order, then each category with what is in it */
    for (int h = -1; h < c->n_bottom; h++) {
        if (h >= 0 && c->bottom[h].key >= 0)
            continue;
        int d = h < 0 ? 0 : c->bottom[h].depth + 1, n = 0;
        char **v = calloc((size_t) c->n_bottom + 2, sizeof *v);
        if (!v)
            continue;
        if (h >= 0)
            v[n++] = strdup(c->bottom[h].name);
        for (int i = h + 1; i < c->n_bottom && c->bottom[i].depth >= d; i++) {
            if (c->bottom[i].depth != d)
                continue;
            if (c->bottom[i].key >= 0) {
                v[n++] = strdup(NAV_BOTTOM_KEY[c->bottom[i].key]);
            } else {
                char ref[80];
                snprintf(ref, sizeof ref, "[%s]", c->bottom[i].name);
                v[n++] = strdup(ref);
            }
        }
        put_list(f, h < 0 ? "bottom" : "bottom-category", v, n);
        free_strings(v, n);
    }
    fprintf(f, "\n[categories]\n");
    for (int i = 0; i < c->n_cat; i++)
        fprintf(f, "%s=%s\n", c->cat_id[i], c->cat_name[i]);
    if (c->has_layout) {
        fprintf(f, "\n[layout]\n");
        put_list(f, "top", c->top, c->n_top);
        for (int k = 0; k < c->n_cats; k++) {
            char **v = calloc((size_t) c->cats[k].n + 2, sizeof *v);
            v[0] = c->cats[k].name;
            memcpy(v + 1, c->cats[k].ids, (size_t) c->cats[k].n * sizeof *v);
            put_list(f, "category", v, c->cats[k].n + 1);
            free(v);
        }
    }
    if (c->n_icon) {
        fprintf(f, "\n[category-icons]\n");
        for (int i = 0; i < c->n_icon; i++)
            fprintf(f, "%s=%s\n", c->icon_cat[i], c->icon_name[i]);
    }
    fprintf(f, "\n[session]\n");
    for (int i = 0; i < N_ACTIONS; i++)
        fprintf(f, "%s=%s\nshow_%s=%s\n", KEYS[i], c->cmd[i], KEYS[i], c->show[i] ? "true" : "false");
    if (fclose(f))
        return 0;
    if (rename(tmp, path) == 0) {
        snprintf(FILE_READ, sizeof FILE_READ, "%s", path);
        return 1;
    }
    return 0;
}
