/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav's settings, ~/.config/slynx/nav.conf (written by slynxsys → Desktop → slynxnav):
 *
 *   [menu]
 *   shown=firefox.desktop;millerx.desktop;
 *   pinned=millerx.desktop;
 *                                   (both for a slynxnav before [layout] menu=, or a file from one)
 *   slynx-known=slynxterm.desktop;  (slynx's own programs offered so far: a new one goes into the category
 *                                   "slynx" by itself, one taken out stays out; ours_add)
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
 *   [program-names]                 (your own name for a program, in the menu only)
 *   thunderbird.desktop=Post
 *
 *   [layout]                        (the menu as sorted in slynxsys, in order: a program, "-" a separator,
 *   menu=@slynxsys;-;slynxterm.desktop;[Games];-;@run;[Session];      "@run" one of its own rows (NAV_KEY),
 *   category=Games;steam.desktop;[Emulators];                         "[Games]" a category, its line below;
 *   category=Emulators;retroarch.desktop;                             one inside another one level deep.
 *   category=Session;@lock;@logout;@poweroff;                         An own row named nowhere: at the end)
 *   top=slynxterm.desktop;          (the programs on their own again, for an older slynxnav)
 *
 * Older files: [layout] without menu=, its top= on top, then the categories; under them the bottom, [menu]
 * bottom= / bottom-category= (own rows without the @), before that loose= / tools= / session=.
 *
 * Without the file: slynx's own programs in "slynx", the session actions on. */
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

const char *const NAV_KEY[N_NAV_KEYS] = { "run", "terminal", "folder", "file", "lock", "suspend",
                                            "hibernate", "logout", "reboot", "poweroff", "slynxsys", "showall", "settings" };
const char *const NAV_LABEL[N_NAV_KEYS] = { N_("Run…"), N_("Open terminal here"), N_("Create folder…"),
                                              N_("Create file…"), N_("Lock screen"), N_("Suspend"),
                                              N_("Hibernate"), N_("Log out"), N_("Restart"), N_("Shut down"),
                                              N_("slynxsys"), N_("Show all"), N_("Nav settings…") };

static void free_strings(char **v, int n)
{
    for (int i = 0; v && i < n; i++)
        free(v[i]);
    free(v);
}

/* ---- the menu's lists ---- */
static int nav_key(const char *s)
{
    for (int k = 0; k < N_NAV_KEYS; k++)
        if (!strcmp(s, NAV_KEY[k]))
            return k;
    return -1;
}

static int cat_named(const NavCat *g, int ng, const char *name, size_t l)
{
    for (int j = 0; j < ng; j++)
        if (strlen(g[j].name) == l && !strncmp(g[j].name, name, l))
            return j;
    return -1;
}

static int is_ref(const char *s)                /* "[Games]": a category */
{
    size_t l = strlen(s);
    return l > 2 && s[0] == '[' && s[l - 1] == ']';
}

static int cat_ref(const NavCat *g, int ng, const char *s)     /* "[Games]": its index, -1 */
{
    return is_ref(s) ? cat_named(g, ng, s + 1, strlen(s) - 2) : -1;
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

static void sep_add(char ***v, int *n)          /* never two in a row */
{
    if (!*n || strcmp((*v)[*n - 1], "-"))
        list_add(v, n, "-");
}

static void ref_add(char ***v, int *n, const char *name)
{
    char ref[1100];
    snprintf(ref, sizeof ref, "[%s]", name);
    list_add(v, n, ref);
}

/* a new category with this name, or "name 2" when there is one: its index, -1 */
static int cat_new(Conf *c, const char *name)
{
    char nm[1060];
    snprintf(nm, sizeof nm, "%s", name);
    for (int k = 2; cat_named(c->cats, c->n_cats, nm, strlen(nm)) >= 0; k++)
        snprintf(nm, sizeof nm, "%s %d", name, k);
    NavCat *t = realloc(c->cats, (size_t) (c->n_cats + 1) * sizeof *t);
    if (!t)
        return -1;
    c->cats = t;
    t[c->n_cats] = (NavCat) { strdup(nm), NULL, 0 };
    return c->n_cats++;
}

/* an older file's bottom, onto the end of c->menu: its list (top) and categories (g); without bottom=, the way
 * before: loose, then Tools and Session, each with its own rows and those named nowhere. A category there may have
 * the name of one of the programs': it gets another, with the same icon */
static void old_bottom(Conf *c, char **top, int n_top, NavCat *g, int ng, char **const old[3], const int n_old[3])
{
    if (old[0] || old[1] || old[2] || n_top + ng == 0) {
        for (int i = 0; old[0] && i < n_old[0]; i++)
            list_add(&top, &n_top, old[0][i]);
        NavCat *t = realloc(g, (size_t) (ng + 2) * sizeof *g);
        if (t) {
            g = t;
            for (int k = 0; k < 2; k++, ng++) { /* Tools: Run … Create file; Session: Lock screen … Shut down */
                g[ng] = (NavCat) { strdup(k ? _("Session") : _("Tools")), NULL, 0 };
                for (int i = 0; old[k + 1] && i < n_old[k + 1]; i++)
                    list_add(&g[ng].ids, &g[ng].n, old[k + 1][i]);
                for (int b = k ? NAV_SESSION : 0; b < (k ? NAV_SLYNXSYS : NAV_SESSION); b++) {
                    int there = 0;              /* named nowhere: into its own, at the end */
                    for (int l = 0; l < 3; l++)
                        for (int i = 0; old[l] && i < n_old[l]; i++)
                            there |= !strcmp(old[l][i], NAV_KEY[b]);
                    if (!there)
                        list_add(&g[ng].ids, &g[ng].n, NAV_KEY[b]);
                }
                ref_add(&top, &n_top, g[ng].name);
            }
        }
    }
    int *to = calloc((size_t) ng + 1, sizeof *to);      /* its categories among all */
    for (int j = 0; to && j < ng; j++) {
        to[j] = cat_new(c, g[j].name);
        const char *icon = conf_cat_icon(c, g[j].name);
        if (to[j] >= 0 && icon && strcmp(c->cats[to[j]].name, g[j].name)) {
            char keep[256];
            snprintf(keep, sizeof keep, "%s", icon);
            conf_set_cat_icon(c, c->cats[to[j]].name, keep);
        }
    }
    for (int j = -1; to && j < ng; j++) {       /* -1: the list itself */
        char **v = j < 0 ? top : g[j].ids;
        int n = j < 0 ? n_top : g[j].n;
        for (int i = 0; i < n; i++) {
            char ***out = j < 0 ? &c->menu : &c->cats[to[j]].ids;
            int *n_out = j < 0 ? &c->n_menu : &c->cats[to[j]].n, r = cat_ref(g, ng, v[i]);
            if (j >= 0 && to[j] < 0)
                break;
            if (r >= 0 && to[r] >= 0) {
                ref_add(out, n_out, c->cats[to[r]].name);
            } else if (nav_key(v[i]) >= 0) {
                char key[40];
                snprintf(key, sizeof key, "@%s", v[i]);
                list_add(out, n_out, key);
            }
        }
    }
    free(to);
    free_strings(top, n_top);
    for (int j = 0; j < ng; j++) {
        free(g[j].name);
        free_strings(g[j].ids, g[j].n);
    }
    free(g);
}

/* ---- the menu, row by row ---- */
void conf_row_add(Conf *c, int depth, int kind, int key, const char *id)
{
    NavRow *t = realloc(c->rows, (size_t) (c->n_rows + 1) * sizeof *t);
    if (!t)
        return;
    c->rows = t;
    t[c->n_rows++] = (NavRow) { depth, kind, key, id ? strdup(id) : NULL };
}

void conf_rows_free(Conf *c)
{
    for (int i = 0; i < c->n_rows; i++)
        free(c->rows[i].id);
    free(c->rows);
    c->rows = NULL;
    c->n_rows = 0;
}

/* a list at depth: each own row once, a category the first time it's named. Two levels, never more: one deeper
 * (written by hand) isn't shown, what is in it goes into the one above */
static void rows_emit(Conf *c, char **v, int n, int depth, int *seen, int *used)
{
    for (int i = 0; i < n; i++) {
        int k = v[i][0] == '@' ? nav_key(v[i] + 1) : -1, j = cat_ref(c->cats, c->n_cats, v[i]);
        size_t l = strlen(v[i]);
        if (!strcmp(v[i], "-")) {
            conf_row_add(c, depth, ROW_SEP, 0, NULL);
        } else if (k >= 0) {
            if (!seen[k])
                conf_row_add(c, depth, ROW_KEY, k, NULL);
            seen[k] = 1;
        } else if (j >= 0) {
            if (used[j])
                continue;
            used[j] = 1;
            if (depth < 2)
                conf_row_add(c, depth, ROW_CAT, 0, c->cats[j].name);
            rows_emit(c, c->cats[j].ids, c->cats[j].n, depth < 2 ? depth + 1 : depth, seen, used);
        } else if (!is_ref(v[i]) && (v[i][0] != '@' || (l > 8 && !strcmp(v[i] + l - 8, ".desktop")))) {
            conf_row_add(c, depth, ROW_APP, 0, v[i]);
        }
    }
}

static int row_full(const Conf *c, int i)       /* a category with something other than categories in it */
{
    for (int j = i + 1; j < c->n_rows && c->rows[j].depth > c->rows[i].depth; j++)
        if (c->rows[j].kind != ROW_CAT)
            return 1;
    return 0;
}

/* a file from before [layout] (or none): pinned on top, then the categories (the usual ones, yours, Other last),
 * each with the programs shown in it; what c->menu has (the bottom) under them */
static void unsorted_menu(Conf *c, SxProgram **apps, int n)
{
    char **v = NULL, **was = c->menu;
    int nv = 0, n_was = c->n_menu, n_names = 0;
    const char *names[256];
    list_add(&v, &nv, "@slynxsys");
    sep_add(&v, &nv);
    for (int p = 0; p < c->n_pinned; p++)
        if (conf_is_shown(c, c->pinned[p]))
            list_add(&v, &nv, c->pinned[p]);
    sep_add(&v, &nv);
    for (int k = 0; k < SX_N_CATEGORIES - 1; k++)
        names[n_names++] = SX_CATEGORIES[k];
    for (int i = 0; i < c->n_cat && n_names < 255; i++) {
        int dup = !strcmp(c->cat_name[i], SX_CATEGORIES[SX_N_CATEGORIES - 1]);
        for (int k = 0; k < n_names; k++)
            dup |= !strcmp(names[k], c->cat_name[i]);
        if (!dup)
            names[n_names++] = c->cat_name[i];
    }
    names[n_names++] = SX_CATEGORIES[SX_N_CATEGORIES - 1];
    for (int k = 0; k < n_names; k++) {
        int g = -1;
        for (int i = 0; i < n; i++) {
            if (!conf_is_shown(c, apps[i]->id) || strcmp(conf_category(c, apps[i]), names[k]))
                continue;
            if (g < 0 && (g = cat_new(c, names[k])) >= 0)
                ref_add(&v, &nv, c->cats[g].name);
            if (g >= 0)
                list_add(&c->cats[g].ids, &c->cats[g].n, apps[i]->id);
        }
    }
    sep_add(&v, &nv);
    for (int i = 0; i < n_was; i++)
        list_add(&v, &nv, was[i]);
    free_strings(was, n_was);
    c->menu = v;
    c->n_menu = nv;
    c->unsorted = 0;
}

static int in_list(char **v, int n, const char *s)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(v[i], s))
            return 1;
    return 0;
}

/* slynx's own programs (SX_CATEGORIES[0]) into the category "slynx", each once: not one that is somewhere in the menu,
 * not one that was offered before (then it was taken out). A menu sorted without that category stays as it is; a new
 * user's gets it. Kept with the next Apply in slynxsys, until then found anew each time */
static void ours_add(Conf *c, SxProgram **apps, int n)
{
    /* a file from before slynx-known=: it could have had these */
    static const char *const BEFORE[] = {
        "millersx.desktop", "slynxterm.desktop", "slynxedit.desktop", "slynxview.desktop", "slynxshot.desktop",
        "slynxsvg.desktop", "slynxtraffic.desktop", "aicovesx.desktop", "slynxvault.desktop", "slynxmail.desktop",
        "slynxcal.desktop", "slynxdisk.desktop", "slynxmedia.desktop", "slynxvoice.desktop", "slynxart.desktop",
    };
    if (!c->has_known && !c->fresh)
        for (size_t i = 0; i < sizeof BEFORE / sizeof BEFORE[0]; i++)
            list_add(&c->known, &c->n_known, BEFORE[i]);
    c->has_known = 1;
    const char *group = SX_CATEGORIES[0];
    int g = cat_named(c->cats, c->n_cats, group, strlen(group)), here = c->fresh;
    for (int i = 0; c->unsorted && !here && i < n; i++)
        here = conf_is_shown(c, apps[i]->id) && !strcmp(conf_category(c, apps[i]), group);
    for (int i = 0; i < n; i++) {
        const char *id = apps[i]->id;
        if (apps[i]->cat || in_list(c->known, c->n_known, id))
            continue;
        list_add(&c->known, &c->n_known, id);
        if (c->unsorted) {
            if (here && !conf_is_shown(c, id))
                list_add(&c->shown, &c->n_shown, id);
            continue;
        }
        int there = in_list(c->menu, c->n_menu, id);
        for (int j = 0; j < c->n_cats && !there; j++)
            there = in_list(c->cats[j].ids, c->cats[j].n, id);
        if (g >= 0 && !there)
            list_add(&c->cats[g].ids, &c->cats[g].n, id);
    }
}

void conf_rows(Conf *c, SxProgram **apps, int n)
{
    int seen[N_NAV_KEYS] = { 0 };
    ours_add(c, apps, n);
    if (c->unsorted)
        unsorted_menu(c, apps, n);
    conf_rows_free(c);
    int *used = calloc((size_t) c->n_cats + 1, sizeof *used);
    if (!used)
        return;
    rows_emit(c, c->menu, c->n_menu, 0, seen, used);
    for (int j = 0; j < c->n_cats; j++)         /* a category named nowhere: on its own at the end */
        if (!used[j]) {
            char **v = NULL;
            int nv = 0;
            ref_add(&v, &nv, c->cats[j].name);
            rows_emit(c, v, nv, 0, seen, used);
            free_strings(v, nv);
        }
    for (int k = 0; k < N_NAV_KEYS; k++) {      /* an own row named nowhere: the same; the last two (an older file
                                                 * has neither) under a separator */
        if (k == NAV_SHOW_ALL && !seen[NAV_SHOW_ALL] && !seen[NAV_SETTINGS])
            conf_row_add(c, 0, ROW_SEP, 0, NULL);
        if (!seen[k])
            conf_row_add(c, 0, ROW_KEY, k, NULL);
    }
    for (int i = c->n_rows - 1; i >= 0; i--)    /* an empty category isn't one */
        if (c->rows[i].kind == ROW_CAT && !row_full(c, i)) {
            free(c->rows[i].id);
            memmove(&c->rows[i], &c->rows[i + 1], (size_t) (c->n_rows - i - 1) * sizeof *c->rows);
            c->n_rows--;
        }
    free(used);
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
    char **top = NULL;                  /* [layout]: menu= the whole menu; the older one top= and the categories */
    int n_top = 0, whole = 0, layout = 0;
    sx_config_path("slynx/nav.conf", FILE_READ, sizeof FILE_READ);
    FILE *f = fopen(FILE_READ, "r");
    if (!f) {
        c->unsorted = c->fresh = 1;
        old_bottom(c, btop, n_btop, g, ng, old, n_old);    /* as it comes: Tools and Session */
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
        } else if (!strcmp(group, "menu") && !strcmp(key, "slynx-known")) {
            free_strings(c->known, c->n_known);
            c->known = split(val, &c->n_known);
            c->has_known = 1;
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
            layout = 1;
            free_strings(top, n_top);
            top = split(val, &n_top);
        } else if (!strcmp(group, "layout") && !strcmp(key, "menu")) {
            whole = 1;
            free_strings(c->menu, c->n_menu);
            c->menu = split(val, &c->n_menu);
        } else if (!strcmp(group, "layout") && !strcmp(key, "category")) {
            int n;
            char **v = split(val, &n);
            layout = 1;
            int k = n > 0 ? cat_named(c->cats, c->n_cats, v[0], strlen(v[0])) : -1;
            if (n > 0 && k < 0)                 /* its name, then what is in it */
                k = cat_new(c, v[0]);
            for (int i = 1; k >= 0 && i < n; i++)
                list_add(&c->cats[k].ids, &c->cats[k].n, v[i]);
            free_strings(v, n);
        } else if (!strcmp(group, "category-icons") && *key && *val) {
            conf_set_cat_icon(c, key, val);
        } else if (!strcmp(group, "program-names") && *key && *val) {
            conf_set_program_name(c, key, val);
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
    if (whole) {
        free_strings(btop, n_btop);
        for (int j = 0; j < ng; j++) {
            free(g[j].name);
            free_strings(g[j].ids, g[j].n);
        }
        free(g);
    } else {
        if (layout) {                           /* the older one: as it was shown, line by line */
            list_add(&c->menu, &c->n_menu, "@slynxsys");
            sep_add(&c->menu, &c->n_menu);
            for (int i = 0; i < n_top; i++)
                list_add(&c->menu, &c->n_menu, top[i]);
            sep_add(&c->menu, &c->n_menu);
            for (int k = 0; k < c->n_cats; k++) {
                int inside = 0;
                for (int j = 0; j < c->n_cats; j++)
                    for (int i = 0; j != k && i < c->cats[j].n; i++)
                        inside |= cat_ref(c->cats, c->n_cats, c->cats[j].ids[i]) == k;
                if (!inside)
                    ref_add(&c->menu, &c->n_menu, c->cats[k].name);
            }
            sep_add(&c->menu, &c->n_menu);
        }
        c->unsorted = !layout;
        old_bottom(c, btop, n_btop, g, ng, old, n_old);
    }
    free_strings(top, n_top);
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

/* "a;b;c;" with ; inside an item written \; */
static void put_item(FILE *f, const char *s)
{
    for (const char *p = s; *p; p++) {
        if (*p == ';' || *p == '\\')
            fputc('\\', f);
        fputc(*p, f);
    }
    fputc(';', f);
}

/* the programs of the menu: all, or only those on their own */
static void put_apps(FILE *f, const char *key, const Conf *c, int all)
{
    fprintf(f, "%s=", key);
    for (int i = 0; i < c->n_rows; i++)
        if (c->rows[i].kind == ROW_APP && (all || c->rows[i].depth == 0))
            put_item(f, c->rows[i].id);
    fputc('\n', f);
}

/* what is in the category at row h, on one line (-1: the menu's own list) */
static void put_rows(FILE *f, const Conf *c, int h)
{
    int d = h < 0 ? 0 : c->rows[h].depth + 1;
    if (h < 0) {
        fputs("menu=", f);
    } else {
        fputs("category=", f);
        put_item(f, c->rows[h].id);
    }
    for (int i = h + 1; i < c->n_rows && c->rows[i].depth >= d; i++) {
        const NavRow *r = &c->rows[i];
        char ref[1100];
        if (r->depth != d || (r->kind == ROW_CAT && !row_full(c, i)))
            continue;
        if (r->kind == ROW_CAT)
            snprintf(ref, sizeof ref, "[%s]", r->id);
        else if (r->kind == ROW_KEY)
            snprintf(ref, sizeof ref, "@%s", NAV_KEY[r->key]);
        else
            snprintf(ref, sizeof ref, "%s", r->kind == ROW_SEP ? "-" : r->id);
        put_item(f, ref);
    }
    fputc('\n', f);
}

/* a list of pairs, key=value: the categories' icons, the programs' names */
static const char *pair_get(char **key, char **val, int n, const char *k)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(key[i], k))
            return val[i];
    return NULL;
}

static void pair_set(char ***key, char ***val, int *n, const char *k, const char *v)     /* v NULL or "": the pair goes */
{
    int i = 0;
    while (i < *n && strcmp((*key)[i], k))
        i++;
    if (i < *n) {
        char *now = v && *v ? strdup(v) : NULL;     /* first: v may be the old one */
        free((*val)[i]);
        (*val)[i] = now;
        if (!now) {
            free((*key)[i]);
            --*n;
            (*key)[i] = (*key)[*n];
            (*val)[i] = (*val)[*n];
        }
        return;
    }
    if (!v || !*v)
        return;
    *key = realloc(*key, (size_t) (*n + 1) * sizeof **key);
    *val = realloc(*val, (size_t) (*n + 1) * sizeof **val);
    (*key)[*n] = strdup(k);
    (*val)[*n] = strdup(v);
    ++*n;
}

const char *conf_cat_icon(const Conf *c, const char *cat)
{
    return pair_get(c->icon_cat, c->icon_name, c->n_icon, cat);
}

void conf_set_cat_icon(Conf *c, const char *cat, const char *icon)
{
    pair_set(&c->icon_cat, &c->icon_name, &c->n_icon, cat, icon);
}

const char *conf_program_name(const Conf *c, const char *id)
{
    return pair_get(c->name_id, c->name_own, c->n_name, id);
}

void conf_set_program_name(Conf *c, const char *id, const char *name)
{
    pair_set(&c->name_id, &c->name_own, &c->n_name, id, name);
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
    put_apps(f, "shown", c, 1);
    put_apps(f, "pinned", c, 0);
    if (c->n_known) {
        fputs("slynx-known=", f);
        for (int i = 0; i < c->n_known; i++)
            put_item(f, c->known[i]);
        fputc('\n', f);
    }
    fprintf(f, "\n[categories]\n");
    for (int i = 0; i < c->n_cat; i++)
        fprintf(f, "%s=%s\n", c->cat_id[i], c->cat_name[i]);
    fprintf(f, "\n[layout]\n");
    put_rows(f, c, -1);
    put_apps(f, "top", c, 0);
    for (int i = 0; i < c->n_rows; i++)
        if (c->rows[i].kind == ROW_CAT && row_full(c, i))   /* an empty one isn't saved */
            put_rows(f, c, i);
    if (c->n_icon) {
        fprintf(f, "\n[category-icons]\n");
        for (int i = 0; i < c->n_icon; i++)
            fprintf(f, "%s=%s\n", c->icon_cat[i], c->icon_name[i]);
    }
    if (c->n_name) {
        fprintf(f, "\n[program-names]\n");
        for (int i = 0; i < c->n_name; i++)
            fprintf(f, "%s=%s\n", c->name_id[i], c->name_own[i]);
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
