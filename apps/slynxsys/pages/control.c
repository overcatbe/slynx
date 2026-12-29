/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → slynxcontrol: which programs are pinned to slynxcontrol (the Super key).
 *
 * Left, every installed program, by category (the same categories as the menu); tick the ones you
 * want in slynxcontrol, or drag them over. Right, the pinned ones in slynxcontrol's order, sorted as
 * slynxnav's menu is (lib/w_tree.c): drag them, Alt + ↑ ↓; Delete or a right click (Unpin) takes
 * them out. Apply writes ~/.config/slynx/control.conf (../../control/launchers.c); slynxcontrol
 * reads it each time it opens. slynxnav's own pins (Desktop → slynxnav) are separate. */
#include "../sys.h"
#include "nav.h"
#include "launchers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    SysForm *form;
    SxWidget *search, *fold, *tree;
    char *row_id[MAX_LAUNCHERS];    /* each pinned row's id (its data in the tree) */
    int n_row_id;
    SxProgram **apps;
    int n_apps;
    Conf conf;
    char ids[MAX_LAUNCHERS][256];   /* the pinned ones, in their order */
    int n;
    int section[64];
    char names[64][64];
    int n_names;
} K;

static int section_for(const char *name)
{
    for (int i = 0; i < K.n_names; i++)
        if (!strcmp(K.names[i], name))
            return K.section[i];
    if (K.n_names == 64)
        return K.section[63];
    snprintf(K.names[K.n_names], sizeof K.names[0], "%s", name);
    K.section[K.n_names] = sx_fold_section(K.fold, _(name));
    return K.section[K.n_names++];
}

static int pinned(const char *id)
{
    for (int i = 0; i < K.n; i++)
        if (!strcmp(K.ids[i], id))
            return 1;
    return 0;
}

static const char *name_of(const char *id)
{
    for (int a = 0; a < K.n_apps; a++)
        if (!strcmp(K.apps[a]->id, id))
            return K.apps[a]->name;
    return id;                          /* not installed any more: its file name */
}

/* a pinned row's id: kept here, the tree holds the pointer */
static char *row_id(const char *id)
{
    for (int i = 0; i < K.n_row_id; i++)
        if (!strcmp(K.row_id[i], id))
            return K.row_id[i];
    if (K.n_row_id == MAX_LAUNCHERS)
        return NULL;
    return K.row_id[K.n_row_id++] = strdup(id);
}

static int tree_row(const char *id)     /* its row, -1 */
{
    for (int r = 0; r < sx_tree_count(K.tree); r++) {
        const char *d = sx_tree_data(K.tree, r);
        if (d && !strcmp(d, id))
            return r;
    }
    return -1;
}

/* the order as the tree has it now */
static void ids_from_tree(void)
{
    K.n = 0;
    for (int r = 0; r < sx_tree_count(K.tree) && K.n < MAX_LAUNCHERS; r++) {
        const char *d = sx_tree_data(K.tree, r);
        if (d && !sx_tree_is_group(K.tree, r))
            snprintf(K.ids[K.n++], sizeof K.ids[0], "%s", d);
    }
}

/* the pinned ones into the tree, in slynxcontrol's order */
static void fill_tree(void)
{
    sx_tree_clear(K.tree);
    for (int k = 0; k < K.n; k++) {
        char *id = row_id(K.ids[k]);
        if (id)
            sx_tree_add_item(K.tree, -1, name_of(id), id);
    }
}

/* the fold's ticks follow the list (after Unpin) */
static void ticks(void)
{
    for (int i = 0; i < sx_fold_count(K.fold); i++) {
        const SxProgram *a = sx_fold_data(K.fold, i);
        sx_fold_set_checked(K.fold, i, pinned(a->id));
    }
}

/* the tree changed (dragged, Alt + ↑ ↓, Delete): the order follows, the ticks too */
static void on_tree(SxWidget *w, void *data)
{
    (void) w; (void) data;
    ids_from_tree();
    ticks();
    form_changed(K.form);
}

/* a tick: on the list at the end, or off it */
static void on_tick(SxWidget *w, void *data)
{
    (void) w; (void) data;
    for (int i = 0; i < sx_fold_count(K.fold); i++) {
        const SxProgram *a = sx_fold_data(K.fold, i);
        int on = sx_fold_checked(K.fold, i), r = tree_row(a->id);
        if (on && r < 0 && sx_tree_count(K.tree) < MAX_LAUNCHERS) {
            char *id = row_id(a->id);
            if (id)
                sx_tree_add_item(K.tree, -1, a->name, id);
        } else if (!on && r >= 0) {
            sx_tree_remove(K.tree, r);
        }
    }
    ids_from_tree();
    form_changed(K.form);
}

/* a program dragged from the left: a line on the right shows where; let go there, it goes there */
static void on_drag(SxWidget *w, int item, int wx, int wy, int drop, void *data)
{
    (void) data;
    const SxProgram *a = sx_fold_data(w, item);
    if (!drop) {
        sx_tree_drop_hint(K.tree, wx, wy, a->name);
        return;
    }
    int r = tree_row(a->id);
    if (r >= 0)
        sx_tree_drop_move(K.tree, r, wx, wy);
    else if (sx_tree_count(K.tree) < MAX_LAUNCHERS) {
        char *id = row_id(a->id);
        if (id)
            sx_tree_drop_new(K.tree, wx, wy, a->name, id);
    }
    ids_from_tree();
    ticks();
    form_changed(K.form);
}

/* a right click on a pinned one: Unpin (the marked ones too) */
static void unpin_pick(SxMenu *m, int item, void *data)
{
    (void) m, (void) item, (void) data;
    int r = sx_tree_menu_at(K.tree);
    if (r < 0)
        return;
    sx_tree_remove_marked(K.tree, r);
    ids_from_tree();
    ticks();
    form_changed(K.form);
}

static void menu_gone(SxMenu *m, void *data)
{
    (void) data;
    sx_menu_free(m);
}

static void on_menu(SxWidget *w, void *data)
{
    (void) data;
    if (sx_tree_menu_at(w) < 0)
        return;
    SxMenu *m = sx_menu_new(w->win->app);
    sx_menu_add(m, _("Unpin"), unpin_pick, NULL);
    sx_menu_on_done(m, menu_gone, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void on_search(SxWidget *w, void *data)
{
    (void) data;
    sx_fold_filter(K.fold, sx_entry_get(w));
}

static void load(SysForm *f)
{
    (void) f;
    conf_load(&K.conf);
    if (K.apps)
        sx_programs_free(K.apps, K.n_apps);
    K.apps = sx_programs_load(&K.n_apps);
    K.n = launchers_load(K.ids, MAX_LAUNCHERS);
    sx_tree_clear(K.tree);
    for (int i = 0; i < K.n_row_id; i++)
        free(K.row_id[i]);
    K.n_row_id = 0;
    fill_tree();
    sx_fold_clear(K.fold);
    K.n_names = 0;
    for (int c = 0; c < SX_N_CATEGORIES; c++)      /* the menu's order; empty ones don't show */
        for (int i = 0; i < K.n_apps; i++)
            if (!strcmp(conf_category(&K.conf, K.apps[i]), SX_CATEGORIES[c])) {
                section_for(SX_CATEGORIES[c]);
                break;
            }
    for (int i = 0; i < K.n_apps; i++)
        sx_fold_item(K.fold, section_for(conf_category(&K.conf, K.apps[i])), K.apps[i]->name,
                     pinned(K.apps[i]->id), K.apps[i]);
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&K, 0, sizeof K);
    K.form = f;
    form_column(f, 1);                  /* the pinned ones right, every program left */
    form_heading(f, N_("Pinned to slynxcontrol"));
    K.tree = sx_tree_new(win);
    sx_widget_on_change(K.tree, on_tree, NULL);
    sx_tree_on_menu(K.tree, on_menu, NULL);
    form_fill(f, K.tree, 300, 45);
    form_column(f, 0);
    form_heading(f, N_("Programs"));
    K.search = sx_entry_new(win, "", _("Find a program…"));
    sx_entry_search(K.search, 1);
    sx_entry_live(K.search, 1);
    sx_widget_on_change(K.search, on_search, NULL);
    form_wide(f, K.search);
    K.fold = sx_fold_new(win);
    sx_widget_on_change(K.fold, on_tick, NULL);
    sx_fold_on_drag(K.fold, on_drag, NULL);
    form_fill(f, K.fold, 180, 0);
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    int ok = launchers_save(K.ids, K.n);
    snprintf(msg, (size_t) len, "%s", ok ? _("Saved: slynxcontrol shows them the next time it opens.")
                                          : _("Couldn't write ~/.config/slynx/control.conf."));
    return ok;
}

const SysPage page_control = {
    .area = N_("Desktop"), .name = N_("slynxcontrol"), .id = "desktop/slynxcontrol",
    .words = "slynxcontrol super key pinned launchers programs overview",
    .about = "slynxcontrol, on the Super key: the programs pinned there. Tick or drag them over from the "
                "left; drag them into order on the right. The menu's own order is on the slynxnav tab.",

    .build = build, .load = load, .apply = apply,
};
