/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → slynxcontrol: which programs are pinned to slynxcontrol (the Super key).
 *
 * Every installed program, by category (the same categories as the menu); tick the ones you want
 * in slynxcontrol. They show in the order you ticked them. Apply writes ~/.config/slynx/
 * control.conf (../../control/launchers.c); slynxcontrol reads it each time it opens. slynxnav's
 * own pins (Desktop → slynxnav) are separate. */
#include "../sys.h"
#include "nav.h"
#include "launchers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ROWS 24                 /* rows for the pinned ones (slynxcontrol shows 12 anyway) */
enum { G_ROW = 1, G_NONE = G_ROW + MAX_ROWS };

static struct {
    SysForm *form;
    SxWidget *search, *fold;
    SxWidget *name[MAX_ROWS], *up[MAX_ROWS], *down[MAX_ROWS], *unpin[MAX_ROWS];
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
    K.section[K.n_names] = sx_fold_section(K.fold, name);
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

/* the pinned ones as rows, in slynxcontrol's order */
static void show_order(void)
{
    for (int k = 0; k < MAX_ROWS; k++) {
        int on = k < K.n;
        form_show_group(K.form, G_ROW + k, on);
        if (!on)
            continue;
        sx_label_set(K.name[k], name_of(K.ids[k]));
        sx_widget_disable(K.up[k], k == 0);
        sx_widget_disable(K.down[k], k == K.n - 1);
    }
    form_show_group(K.form, G_NONE, K.n == 0);
}

/* the fold's ticks follow the list (after Unpin) */
static void ticks(void)
{
    for (int i = 0; i < sx_fold_count(K.fold); i++) {
        const SxProgram *a = sx_fold_data(K.fold, i);
        sx_fold_set_checked(K.fold, i, pinned(a->id));
    }
}

static void on_row(SxWidget *w, void *data)
{
    int k = (int) (long) data;
    if (k >= K.n)
        return;
    char tmp[256];
    if (w == K.up[k] && k > 0) {
        memcpy(tmp, K.ids[k - 1], sizeof tmp);
        memcpy(K.ids[k - 1], K.ids[k], sizeof tmp);
        memcpy(K.ids[k], tmp, sizeof tmp);
    } else if (w == K.down[k] && k < K.n - 1) {
        memcpy(tmp, K.ids[k + 1], sizeof tmp);
        memcpy(K.ids[k + 1], K.ids[k], sizeof tmp);
        memcpy(K.ids[k], tmp, sizeof tmp);
    } else if (w == K.unpin[k]) {
        memmove(&K.ids[k], &K.ids[k + 1], (size_t) (K.n - k - 1) * sizeof K.ids[0]);
        K.n--;
        ticks();
    } else {
        return;
    }
    show_order();
    form_changed(K.form);
}

/* a tick: on the list at the end, or off it */
static void on_tick(SxWidget *w, void *data)
{
    (void) w; (void) data;
    for (int i = 0; i < sx_fold_count(K.fold); i++) {
        const SxProgram *a = sx_fold_data(K.fold, i);
        int on = sx_fold_checked(K.fold, i), was = pinned(a->id);
        if (on && !was && K.n < MAX_LAUNCHERS) {
            snprintf(K.ids[K.n++], sizeof K.ids[0], "%s", a->id);
        } else if (!on && was) {
            for (int k = 0; k < K.n; k++)
                if (!strcmp(K.ids[k], a->id)) {
                    memmove(&K.ids[k], &K.ids[k + 1], (size_t) (K.n - k - 1) * sizeof K.ids[0]);
                    K.n--;
                    break;
                }
        }
    }
    show_order();
    form_changed(K.form);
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
    show_order();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&K, 0, sizeof K);
    K.form = f;
    form_column(f, 1);                  /* the pinned ones right, every program left */
    form_heading(f, N_("Pinned to slynxcontrol"));
    for (int k = 0; k < MAX_ROWS; k++) {
        form_group(f, G_ROW + k);
        K.name[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        K.up[k] = sx_button_new(win, _("↑"), SX_BUTTON_NORMAL);
        K.down[k] = sx_button_new(win, _("↓"), SX_BUTTON_NORMAL);
        K.unpin[k] = sx_button_new(win, _("Unpin"), SX_BUTTON_NORMAL);
        SxWidget *b[] = { K.up[k], K.down[k], K.unpin[k] };
        for (int i = 0; i < 3; i++)
            sx_widget_on_change(b[i], on_row, (void *) (long) k);
        form_item(f, K.name[k], b, 3);
    }
    form_group(f, G_NONE);
    form_text(f, N_("Nothing pinned yet: tick programs on the left."));
    form_group(f, 0);
    form_column(f, 0);
    form_heading(f, N_("Programs"));
    K.search = sx_entry_new(win, "", _("Find a program…"));
    sx_entry_live(K.search, 1);
    sx_widget_on_change(K.search, on_search, NULL);
    form_wide(f, K.search);
    K.fold = sx_fold_new(win);
    sx_widget_on_change(K.fold, on_tick, NULL);
    form_fill(f, K.fold, 400, 0);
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
    .about = "slynxcontrol, on the Super key: the programs pinned there. Tick them on the left; ↑ ↓ on "
                "the right put them in order. The menu's own order is on the slynxnav tab.",

    .build = build, .load = load, .apply = apply,
};
