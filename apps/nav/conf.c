/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav's settings, ~/.config/slynx/nav.conf (written by slynxsys → Desktop → slynxnav):
 *
 *   [menu]
 *   shown=firefox.desktop;millerx.desktop;
 *   pinned=millerx.desktop;
 *   [session]
 *   lock=auto
 *   show_lock=true
 *   [entry My backup]
 *   command=~/bin/backup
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

void conf_load(Conf *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < N_ACTIONS; i++) {
        c->cmd[i] = strdup("auto");
        c->show[i] = 1;
    }
    sx_config_path("slynx/nav.conf", FILE_READ, sizeof FILE_READ);
    FILE *f = fopen(FILE_READ, "r");
    if (!f)
        return;
    /* every line whole, however long: the menu's programs are one line (shown=…, a category's in
     * [layout]); a fixed buffer cut it after about 160 and the rest was gone, on the next save too */
    char *line = NULL, group[256] = "";
    size_t line_cap = 0;
    int ncap = 0, catcap = 0;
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
        } else if (!strncmp(group, "entry ", 6) && !strcmp(key, "command") && *val) {
            if (c->n_custom + 1 >= ncap) {
                ncap = ncap ? 2 * ncap : 8;
                c->custom_name = realloc(c->custom_name, ncap * sizeof *c->custom_name);
                c->custom_cmd = realloc(c->custom_cmd, ncap * sizeof *c->custom_cmd);
            }
            c->custom_name[c->n_custom] = strdup(group + 6);
            c->custom_cmd[c->n_custom] = strdup(val);
            c->n_custom++;
        }
    }
    free(line);
    fclose(f);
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
    for (int i = 0; i < c->n_custom; i++)
        fprintf(f, "\n[entry %s]\ncommand=%s\n", c->custom_name[i], c->custom_cmd[i]);
    if (fclose(f))
        return 0;
    if (rename(tmp, path) == 0) {
        snprintf(FILE_READ, sizeof FILE_READ, "%s", path);
        return 1;
    }
    return 0;
}
