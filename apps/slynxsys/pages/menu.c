/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → slynxnav: the menu, built the way it will look.
 *
 * Left, every installed program, in the category its .desktop file names; ticked = in your menu.
 * Right, your menu as slynxnav shows it: programs on their own on top, then your categories in
 * your order, each with its programs in your order (lib/w_tree.c).
 *
 *   tick, untick or drag a program from the left   it goes into the menu or out of it
 *   drag inside the menu (Alt + ↑ ↓ too)           reorder, into a category, out to the top
 *   right click in the menu                       New category (not on a program inside one: there are
 *                                                 no categories in categories), Rename, Icon…, Remove from menu (a category
 *                                                 with its programs; Ctrl / Shift + click marks
 *                                                 several, Delete removes them too). Removed means
 *                                                 out of the menu: the programs stay installed
 *   ▸ / ▾ (← →)                                    fold a category (they start folded)
 *
 * A category whose last program leaves goes by itself (a new one stays until something was in
 * it; still empty at Apply, it isn't saved). A fixed row shows slynxsys on top.
 * Under a line, the menu's bottom: the Tools flyout (Run … Create file) and the Session flyout
 * (Lock screen … Shut down); a row dragged out of one stands on its own, above them, back in it goes
 * in again. Nothing there can be removed, and each row goes only into its own flyout (a locked
 * tree). [menu] loose= / tools= / session= in nav.conf, with Apply.
 *
 * A program installed since you last looked has a ★, on its category too; the ★ goes once you've
 * opened that category. What has been seen is kept in ~/.local/state/slynx/nav-known straight away
 * (it isn't a setting: no Apply). The first time, everything installed counts as seen.
 *
 * Icon… on a category: slynx's icons to choose from, in groups (useful, funny, weather, sport, music,
 * nature, animals, the fun languages' …), or As it comes (the usual
 * one); [category-icons] in nav.conf, shown when "Icons in the menu" is on.
 *
 * Apply writes [layout] into ~/.config/slynx/nav.conf (and shown / pinned for the old way); the
 * menu reads it every time it opens. A nav.conf without [layout] is read the old way once and
 * shown as a layout here. Programs no longer installed drop out on the next Apply. */
#include "../sys.h"
#include "nav.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Conf conf;
    SxProgram **apps;
    int n_apps;
    SxWidget *search, *fold, *tree, *newcat;
    SxWidget *bottom;           /* the menu's bottom, under the line: rows of their own, Tools, Session */
    char **known;              /* programs already seen (★ for the others) */
    int n_known;
    int menu_row;               /* the row the right click was on, for its answers */
} M;

/* ---- what has been seen ---- */
static void known_path(char *out, size_t n)
{
    const char *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    if (state && *state == '/')
        snprintf(out, n, "%s/slynx/nav-known", state);
    else
        snprintf(out, n, "%s/.local/state/slynx/nav-known", home ? home : "");
}

static int is_known(const char *id)
{
    for (int i = 0; i < M.n_known; i++)
        if (!strcmp(M.known[i], id))
            return 1;
    return 0;
}

static void add_known(const char *id)
{
    if (is_known(id))
        return;
    M.known = realloc(M.known, (size_t) (M.n_known + 1) * sizeof *M.known);
    M.known[M.n_known++] = strdup(id);
}

static void known_save(void)
{
    char path[1024], tmp[1100];
    known_path(path, sizeof path);
    sx_mkdirs_for(path, 0700);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "# programs slynxsys → slynxnav has shown you (the others get a ★)\n");
    for (int i = 0; i < M.n_known; i++)
        fprintf(f, "%s\n", M.known[i]);
    if (fclose(f) == 0)
        rename(tmp, path);
    else
        remove(tmp);
}

static void known_load(void)
{
    for (int i = 0; i < M.n_known; i++)
        free(M.known[i]);
    free(M.known);
    M.known = NULL;
    M.n_known = 0;
    char path[1024], line[1024];
    known_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) {                           /* the first time: all of today's programs are known */
        for (int i = 0; i < M.n_apps; i++)
            add_known(M.apps[i]->id);
        known_save();
        return;
    }
    while (fgets(line, sizeof line, f)) {
        char *l = sx_trim(line);
        if (*l && *l != '#')
            add_known(l);
    }
    fclose(f);
}

/* ---- the two sides in step ---- */
static SxProgram *app_by_id(const char *id)
{
    for (int i = 0; i < M.n_apps; i++)
        if (!strcmp(M.apps[i]->id, id))
            return M.apps[i];
    return NULL;
}

static void ticks_follow(void)          /* ticked on the left = in the menu on the right */
{
    for (int i = 0; i < sx_fold_count(M.fold); i++)
        sx_fold_set_checked(M.fold, i, sx_tree_find(M.tree, sx_fold_data(M.fold, i)) >= 0);
}

static void add_to_menu(SxProgram *a)   /* at the end of its own category (made at the end if new) */
{
    if (sx_tree_find(M.tree, a) >= 0)
        return;
    const char *cat = SX_CATEGORIES[a->cat];
    int g = sx_tree_find_group(M.tree, cat);
    if (g < 0)
        g = sx_tree_add_group(M.tree, cat, NULL);
    sx_tree_add_item(M.tree, g, a->name, a);
}

static void remove_from_menu(SxProgram *a)
{
    int r = sx_tree_find(M.tree, a);
    if (r >= 0)
        sx_tree_remove(M.tree, r);
}

static void on_tick(SxWidget *w, void *data)
{
    (void) data;
    int k = sx_fold_last_changed(w);
    if (k >= 0) {
        SxProgram *a = sx_fold_data(w, k);
        if (sx_fold_checked(w, k))
            add_to_menu(a);
        else
            remove_from_menu(a);
    } else {                            /* a whole section's box: what it ticked or cleared */
        int s = -1 - k;
        for (int i = 0; i < sx_fold_count(w); i++)
            if (sx_fold_item_section(w, i) == s) {
                if (sx_fold_checked(w, i))
                    add_to_menu(sx_fold_data(w, i));
                else
                    remove_from_menu(sx_fold_data(w, i));
            }
    }
    ticks_follow();
    form_changed(M.form);
}

static void on_tree(SxWidget *w, void *data)
{
    (void) w; (void) data;
    ticks_follow();
    form_changed(M.form);
}

/* a name dragged from the left: a line in the menu shows where; let go there, it goes there */
static void on_drag(SxWidget *w, int item, int wx, int wy, int drop, void *data)
{
    (void) data;
    SxProgram *a = sx_fold_data(w, item);
    if (!drop) {
        sx_tree_drop_hint(M.tree, wx, wy, a->name);
        return;
    }
    int r = sx_tree_find(M.tree, a);
    if (r >= 0)
        sx_tree_drop_move(M.tree, r, wx, wy);
    else
        sx_tree_drop_new(M.tree, wx, wy, a->name, a);
}

/* a category opened on the left: its new programs have been seen */
static void on_open(SxWidget *w, void *data)
{
    (void) data;
    int s = sx_fold_open_section(w), seen = 0;
    for (int i = 0; i < sx_fold_count(w); i++)
        if (sx_fold_item_section(w, i) == s && sx_fold_marked(w, i)) {
            add_known(((SxProgram *) sx_fold_data(w, i))->id);
            sx_fold_set_mark(w, i, 0);
            seen = 1;
        }
    if (seen)
        known_save();
}

static void on_search(SxWidget *w, void *data)
{
    (void) data;
    sx_fold_filter(M.fold, sx_entry_get(w));
}

/* ---- categories: new, rename, out of the menu ---- */
static int name_ok(char *name)          /* trimmed in place; something a category can be called */
{
    char *n = name;
    while (*n == ' ')
        n++;
    memmove(name, n, strlen(n) + 1);
    for (char *e = name + strlen(name); e > name && e[-1] == ' ';)
        *--e = 0;
    return *name && !strpbrk(name, "=[]\n\r");
}

static int group_row(int row)           /* the category a row is in (or is), -1 none */
{
    for (int r = row; r >= 0 && r < sx_tree_count(M.tree); r--) {
        if (sx_tree_is_group(M.tree, r))
            return r;
        if (sx_tree_depth(M.tree, r) == 0)
            return -1;
    }
    return -1;
}

static void new_answer(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !sys_form_is(M.form, M.token))
        return;
    char name[64];
    snprintf(name, sizeof name, "%s", text ? text : "");
    if (!name_ok(name))
        return;
    int g = sx_tree_find_group(M.tree, name);
    if (g < 0)
        g = sx_tree_insert_group(M.tree, group_row(M.menu_row), name, NULL);
    sx_tree_select(M.tree, g);
    on_tree(M.tree, NULL);
}

static void ask_new(void)
{
    const char *const B[] = { _("Cancel"), _("Create") };
    sx_ask_text(sys_app(), form_window(M.form), _("New category"), _("Its name:"), "", -1, B, 2, new_answer, NULL);
}

static void rename_answer(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !sys_form_is(M.form, M.token))
        return;
    int g = M.menu_row;
    char name[64];
    snprintf(name, sizeof name, "%s", text ? text : "");
    if (g < 0 || g >= sx_tree_count(M.tree) || !sx_tree_is_group(M.tree, g) || !name_ok(name))
        return;
    int other = sx_tree_find_group(M.tree, name);
    if (other >= 0 && other != g) {
        sys_status(_("There is a category with that name already."));
        return;
    }
    const char *old = sx_tree_label(M.tree, g), *icon = conf_cat_icon(&M.conf, old);
    if (icon) {                         /* its icon goes with it */
        char keep[128];
        snprintf(keep, sizeof keep, "%s", icon);
        conf_set_cat_icon(&M.conf, old, NULL);
        conf_set_cat_icon(&M.conf, name, keep);
    }
    sx_tree_set_label(M.tree, g, name);
    on_tree(M.tree, NULL);
}

/* ---- Icon… : a category's own icon, from slynx's icons in groups (tools/icons/draw.py: CATS, NAV, the
 * places, MORE) ---- */
static const char *const IC_SLYNX[] = {
    "applications-accessories", "applications-development", "applications-education", "applications-games",
    "applications-graphics", "applications-internet", "applications-multimedia", "applications-office",
    "applications-science", "applications-system", "applications-other", "applications-ai",
    "slynxsys-appearance", "slynxsys-programs", "slynxsys-system", "slynxsys-tools", "slynxsys-ai",
    "slynxsys-security", "slynxsys-server", "slynxsys-documentation", "slynxsys-input", "slynxsys-sound",
    "slynxsys-network", "slynxsys-power", "slynxsys-hardware", "slynxsys-disks", "slynxsys-sensors", "slynxsys-startup",
    "slynxsys-web", "slynxsys-wireguard", "slynxsys-remote",
};
static const char *const IC_PLACES[] = {
    "computer", "drive-harddisk", "drive-optical", "drive-removable-media", "media-flash", "network-server",
    "network-workgroup", "folder", "folder-documents", "folder-download", "folder-music", "folder-pictures",
    "folder-publicshare", "folder-remote", "folder-templates", "folder-videos", "user-home", "user-desktop",
    "user-bookmarks", "bookmark-new", "starred", "document-new", "user-trash",
};
static const char *const IC_USEFUL[] = {
    "cat-music", "cat-video", "cat-photos", "cat-chat", "cat-mail", "cat-writing", "cat-money", "cat-books",
    "cat-calendar", "cat-weather", "cat-maps", "cat-virtual", "cat-retro", "cat-3d", "cat-fonts", "cat-backup",
    "cat-cloud", "cat-kids",
};
static const char *const IC_FUNNY[] = {
    "fun-lynx-paw", "fun-rubber-duck", "fun-coffee", "fun-rocket", "fun-ghost", "fun-sleeping-cat", "fun-robot",
    "fun-ufo", "fun-cactus", "fun-crown", "fun-wine", "fun-beer", "fun-puking-cat",
};
static const char *const IC_FUN_LANGUAGES[] = {
    "lolcat-cat", "lolcat-cat-in-box", "pirate-hat", "pirate-parrot", "pirate-chest", "pirate-skull",
    "pirate-rum", "pirate-flag", "wizard-hat", "wizard-wand", "wizard-crystal-ball", "wizard-spellbook",
};
static const char *const IC_WEATHER[] = {
    "weather-sunny", "weather-partly-cloudy", "weather-cloudy", "weather-rain", "weather-heavy-rain",
    "weather-snow", "weather-thunder", "weather-fog", "weather-wind", "weather-moon", "weather-night-cloudy",
    "weather-rainbow", "weather-hot", "weather-cold", "weather-sunrise", "weather-umbrella",
};
static const char *const IC_SPORT[] = {
    "sport-football", "sport-basketball", "sport-tennis", "sport-bicycle", "sport-shoe", "sport-dumbbell",
    "sport-trophy", "sport-medal", "sport-mountain", "sport-swimming", "sport-stopwatch", "sport-chess",
};
static const char *const IC_MUSIC[] = {
    "music-guitar", "music-electric-guitar", "music-piano", "music-drum", "music-microphone",
    "music-headphones", "music-vinyl", "music-speaker", "music-cassette", "music-metronome", "music-mixer",
    "music-radio",
};
static const char *const IC_NATURE[] = {
    "nature-mountains", "nature-sea", "nature-sailboat", "nature-beach", "nature-island", "nature-pine",
    "nature-tree", "nature-forest", "nature-flower", "nature-leaf",
};
static const char *const IC_ANIMALS[] = {
    "animal-fish", "animal-bird", "animal-owl", "animal-fox", "animal-dog", "animal-bear", "animal-rabbit",
    "animal-butterfly", "animal-turtle", "animal-whale", "animal-bee",
};
static const char *const IC_WIENERISCH[] = {
    "wien-melange", "wien-riesenrad", "wien-sachertorte", "wien-schnitzel",
};
#define ICONS_OF(a) a, (int) (sizeof a / sizeof a[0])
static const struct {
    const char *title;
    const char *const *icons;
    int n;
} ICON_GROUPS[] = {
    { N_("slynx"), ICONS_OF(IC_SLYNX) },
    { N_("Places"), ICONS_OF(IC_PLACES) },
    { N_("Useful"), ICONS_OF(IC_USEFUL) },
    { N_("Funny"), ICONS_OF(IC_FUNNY) },
    { N_("Fun languages"), ICONS_OF(IC_FUN_LANGUAGES) },
    { N_("Weather"), ICONS_OF(IC_WEATHER) },
    { N_("Sport"), ICONS_OF(IC_SPORT) },
    { N_("Music"), ICONS_OF(IC_MUSIC) },
    { N_("Nature"), ICONS_OF(IC_NATURE) },
    { N_("Animals"), ICONS_OF(IC_ANIMALS) },
    { N_("Wienerisch"), ICONS_OF(IC_WIENERISCH) },
};
#define N_ICON_GROUPS ((int) (sizeof ICON_GROUPS / sizeof ICON_GROUPS[0]))
static SysDialog *ICON_DLG;
static char ICON_FOR[64];               /* the category it's for */

static void icon_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    ICON_DLG = NULL;
}

static void icon_set(const char *icon)
{
    if (!sys_form_is(M.form, M.token) || sx_tree_find_group(M.tree, ICON_FOR) < 0)
        return;
    conf_set_cat_icon(&M.conf, ICON_FOR, icon);
    form_changed(M.form);               /* saved with Apply, as the rest of the menu */
    if (ICON_DLG)
        sys_dialog_close(ICON_DLG);
}

static void on_icon_pick(SxWidget *w, void *data)
{
    (void) w;
    icon_set(data);
}

static void on_icon_usual(SxWidget *w, void *data)
{
    (void) w; (void) data;
    icon_set(NULL);
}

static void ask_icon(int row)
{
    if (ICON_DLG)
        sys_dialog_close(ICON_DLG);
    snprintf(ICON_FOR, sizeof ICON_FOR, "%s", sx_tree_label(M.tree, row));
    char title[160];
    snprintf(title, sizeof title, _("Icon for “%s”"), ICON_FOR);
    ICON_DLG = sys_dialog_new(title, NULL, 680, 560, icon_gone, NULL);   /* ten icons a row */
    SysForm *f = sys_dialog_form(ICON_DLG);
    SxWindow *win = form_window(f);
    form_text(f, N_("Shown in the menu when “Icons in the menu” is on. Apply saves it."));
    const char *now = conf_cat_icon(&M.conf, ICON_FOR);
    for (int g = 0; g < N_ICON_GROUPS; g++) {     /* each group under its heading, ten a row */
        form_heading(f, ICON_GROUPS[g].title);
        SxWidget *grid[64];
        int n = ICON_GROUPS[g].n < 64 ? ICON_GROUPS[g].n : 64;
        for (int i = 0; i < n; i++) {
            const char *ic = ICON_GROUPS[g].icons[i];
            grid[i] = sx_button_new(win, "", now && !strcmp(now, ic) ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
            sx_button_set_icon(grid[i], ic, ic);
            sx_widget_on_change(grid[i], on_icon_pick, (void *) ic);
        }
        form_line_left(f, grid, n);
        form_per_line(f, 10);
    }
    sys_dialog_button(ICON_DLG, _("As it comes"), SX_BUTTON_NORMAL, on_icon_usual);
    sys_dialog_ready(ICON_DLG);
    sys_dialog_near_pointer(ICON_DLG);
}

enum { MA_NEW, MA_RENAME, MA_ICON, MA_REMOVE };       /* MA_REMOVE: what is marked, or the row clicked */

static void menu_free_later(SxApp *a, void *m)
{
    (void) a;
    sx_menu_free(m);
}

static void menu_done(SxMenu *m, void *data)
{
    (void) data;
    sx_after(sys_app(), 0, menu_free_later, m);     /* "done" comes before the action runs */
}

static void menu_do(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    if (!sys_form_is(M.form, M.token))
        return;
    int r = M.menu_row;
    switch ((int) (long) data) {
    case MA_NEW:
        ask_new();
        break;
    case MA_RENAME: {
        const char *const B[] = { _("Cancel"), _("Rename") };
        sx_ask_text(sys_app(), form_window(M.form), _("Rename category"), _("Its name:"), sx_tree_label(M.tree, r), -1,
                    B, 2, rename_answer, NULL);
        break;
    }
    case MA_ICON:
        ask_icon(r);
        break;
    case MA_REMOVE:
        sx_tree_remove_marked(M.tree, r);   /* out of the menu only: still installed, unticked on the left */
        on_tree(M.tree, NULL);
        break;
    }
}

static void on_menu(SxWidget *w, void *data)
{
    (void) data;
    M.menu_row = sx_tree_menu_at(w);
    int r = M.menu_row;
    SxMenu *m = sx_menu_new(sys_app());
    int marked = sx_tree_marked_count(w);
    if (marked > 1) {
        char t[64];
        snprintf(t, sizeof t, ngettext("Remove %d from the menu", "Remove %d from the menu", (unsigned long) marked),
                 marked);
        sx_menu_add(m, t, menu_do, (void *) MA_REMOVE);
        sx_menu_add_separator(m);
    } else if (r >= 0 && sx_tree_is_group(w, r)) {
        sx_menu_add(m, _("Rename…"), menu_do, (void *) MA_RENAME);
        sx_menu_add(m, _("Icon…"), menu_do, (void *) MA_ICON);
        sx_menu_add(m, sx_tree_group_size(w, r) ? _("Remove from the menu, with its programs") : _("Remove from the menu"),
                    menu_do, (void *) MA_REMOVE);
        sx_menu_add_separator(m);
    } else if (r >= 0) {
        sx_menu_add(m, _("Remove from the menu"), menu_do, (void *) MA_REMOVE);
        if (sx_tree_depth(w, r) < 1)
            sx_menu_add_separator(m);
    }
    /* a new category is one at the top (no categories in categories): not offered on a program
     * inside one, where it looked like it would go in there */
    if (r < 0 || sx_tree_depth(w, r) < 1 || marked > 1)
        sx_menu_add(m, _("New category…"), menu_do, (void *) MA_NEW);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void on_new_button(SxWidget *w, void *data)
{
    (void) w; (void) data;
    M.menu_row = sx_tree_selected(M.tree);
    ask_new();
}

/* ---- the page ---- */
static void fill_fold(void)
{
    int section[SX_N_CATEGORIES];       /* the fold's section for each category, -1 none */
    sx_fold_clear(M.fold);
    for (int c = 0; c < SX_N_CATEGORIES; c++)
        section[c] = -1;
    for (int c = 0; c < SX_N_CATEGORIES; c++)       /* sections in the usual order, only with programs */
        for (int i = 0; i < M.n_apps; i++)
            if (M.apps[i]->cat == c) {
                section[c] = sx_fold_section(M.fold, SX_CATEGORIES[c]);
                break;
            }
    for (int i = 0; i < M.n_apps; i++) {
        int it = sx_fold_item(M.fold, section[M.apps[i]->cat], M.apps[i]->name, 0, M.apps[i]);
        sx_fold_set_mark(M.fold, it, !is_known(M.apps[i]->id));
    }
}

/* nav.conf from before [layout]: pinned on top, then the categories the old way (the usual ones,
 * yours, Other last), each with the programs shown in it */
static void tree_from_old(void)
{
    Conf *c = &M.conf;
    for (int p = 0; p < c->n_pinned; p++) {
        SxProgram *a = app_by_id(c->pinned[p]);
        if (a && conf_is_shown(c, a->id) && sx_tree_find(M.tree, a) < 0)
            sx_tree_add_item(M.tree, -1, a->name, a);
    }
    const char *names[256];
    int n = 0;
    for (int k = 0; k < SX_N_CATEGORIES - 1; k++)
        names[n++] = SX_CATEGORIES[k];
    for (int i = 0; i < c->n_cat && n < 255; i++) {
        int dup = 0;
        for (int k = 0; k < n; k++)
            dup |= !strcmp(names[k], c->cat_name[i]);
        if (!dup && strcmp(c->cat_name[i], SX_CATEGORIES[SX_N_CATEGORIES - 1]))
            names[n++] = c->cat_name[i];
    }
    names[n++] = SX_CATEGORIES[SX_N_CATEGORIES - 1];
    for (int k = 0; k < n; k++) {
        int g = -1;
        for (int i = 0; i < M.n_apps; i++) {
            SxProgram *a = M.apps[i];
            if (!conf_is_shown(c, a->id) || strcmp(conf_category(c, a), names[k]) || sx_tree_find(M.tree, a) >= 0)
                continue;
            if (g < 0)
                g = sx_tree_add_group(M.tree, names[k], NULL);
            sx_tree_add_item(M.tree, g, a->name, a);
        }
    }
}

static void fill_tree(void)
{
    Conf *c = &M.conf;
    sx_tree_clear(M.tree);
    if (!c->has_layout) {
        tree_from_old();
        return;
    }
    for (int i = 0; i < c->n_top; i++) {
        SxProgram *a = app_by_id(c->top[i]);
        if (a && sx_tree_find(M.tree, a) < 0)
            sx_tree_add_item(M.tree, -1, a->name, a);
    }
    for (int k = 0; k < c->n_cats; k++) {
        int g = sx_tree_add_group(M.tree, c->cats[k].name, NULL);
        for (int i = 0; i < c->cats[k].n; i++) {
            SxProgram *a = app_by_id(c->cats[k].ids[i]);
            if (a && sx_tree_find(M.tree, a) < 0)
                sx_tree_add_item(M.tree, g, a->name, a);
        }
    }
}

/* the menu's bottom: its rows of their own, then the two flyouts with theirs (open), as nav.conf
 * has them. An item is its number + 1; a flyout's data is its key, an item's home its flyout's */
static const char TOOLS_KEY[] = "tools", SESSION_KEY[] = "session";

static void bottom_add(int group, int b)
{
    int row = sx_tree_add_item(M.bottom, group, _(NAV_BOTTOM_LABEL[b]), (void *) (intptr_t) (b + 1));
    sx_tree_set_home(M.bottom, row, (void *) (b < BOTTOM_SESSION ? TOOLS_KEY : SESSION_KEY));
}

static void fill_bottom(void)
{
    const Conf *c = &M.conf;
    sx_tree_clear(M.bottom);
    for (int i = 0; i < c->n_loose; i++)
        bottom_add(-1, c->loose[i]);
    int g = sx_tree_insert_group(M.bottom, -1, _("Tools"), (void *) TOOLS_KEY);
    for (int i = 0; i < c->n_tools; i++)
        bottom_add(g, c->in_tools[i]);
    g = sx_tree_insert_group(M.bottom, -1, _("Session"), (void *) SESSION_KEY);
    for (int i = 0; i < c->n_session; i++)
        bottom_add(g, c->in_session[i]);
}

static void load(SysForm *f)
{
    (void) f;
    conf_load(&M.conf);
    if (M.apps)
        sx_programs_free(M.apps, M.n_apps);
    M.apps = sx_programs_load(&M.n_apps);
    known_load();
    fill_fold();
    fill_tree();
    ticks_follow();
    fill_bottom();
}

static void on_bottom(SxWidget *w, void *data)
{
    (void) w; (void) data;
    form_changed(M.form);               /* saved with Apply, as the rest of the menu */
}

/* the programs' icons in the menu: off unless switched on; saved at once, slynxnav reads it the
 * next time it opens */
static void on_icons(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w))
        sx_setting_put("nav", "icons", "on");
    else
        sx_setting_remove("nav", "icons");
    sys_status(sx_settings_save(w->win->app, "nav") ? _("Saved.") : _("Couldn't write ~/.config/slynx/nav."));
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    M.form = f;
    M.token = form_token(f);
    M.menu_row = -1;
    form_heading(f, N_("Programs"));
    M.search = sx_entry_new(win, "", _("Find a program…"));
    sx_entry_search(M.search, 1);
    sx_entry_live(M.search, 1);
    sx_widget_on_change(M.search, on_search, NULL);
    form_wide(f, M.search);
    M.fold = sx_fold_new(win);
    sx_widget_on_change(M.fold, on_tick, NULL);
    sx_fold_on_open(M.fold, on_open, NULL);
    sx_fold_on_drag(M.fold, on_drag, NULL);
    form_fill(f, M.fold, 400, 0);      /* every header, and as much of the open one as the window has */
    form_column(f, 1);                  /* every program left, your menu right */
    form_heading(f, N_("Your menu"));
    SxWidget *icons = sx_toggle_new(win, _("Icons in the menu"), sx_setting_bool("nav", "icons", 0));
    sx_widget_on_change(icons, on_icons, NULL);
    form_line_left(f, &icons, 1);
    M.newcat = sx_button_new(win, _("New category…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.newcat, on_new_button, NULL);
    form_line_left(f, &M.newcat, 1);
    M.tree = sx_tree_new(win);
    sx_widget_on_change(M.tree, on_tree, NULL);
    sx_tree_on_menu(M.tree, on_menu, NULL);
    sx_tree_set_fixed(M.tree, "slynxsys", NULL);
    form_fill(f, M.tree, 400, 60);
    /* under a line, the menu's bottom: Tools and Session, their rows dragged out to stand on their
     * own or back in; nothing taken out, no other rows in (locked) */
    form_wide(f, sx_rule_new(win));
    M.bottom = sx_tree_new(win);
    sx_tree_locked(M.bottom, 1);
    sx_widget_on_change(M.bottom, on_bottom, NULL);
    form_tall(f, M.bottom, 12 * 28 + 10);   /* its twelve rows, always all there */
}

static void free_list(char **v, int n)
{
    for (int i = 0; i < n; i++)
        free(v[i]);
    free(v);
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    Conf *c = &M.conf;
    int n = sx_tree_count(M.tree);
    /* the menu as it stands: the loose ones, then each category with its programs */
    free_list(c->top, c->n_top);
    for (int k = 0; k < c->n_cats; k++) {
        free(c->cats[k].name);
        free_list(c->cats[k].ids, c->cats[k].n);
    }
    free(c->cats);
    c->top = calloc((size_t) n + 1, sizeof *c->top);
    c->cats = calloc((size_t) n + 1, sizeof *c->cats);
    c->n_top = c->n_cats = 0;
    for (int r = 0; r < n; r++) {
        if (sx_tree_is_group(M.tree, r)) {
            NavCat *k = &c->cats[c->n_cats++];
            k->name = strdup(sx_tree_label(M.tree, r));
            k->ids = calloc((size_t) sx_tree_group_size(M.tree, r) + 1, sizeof *k->ids);
            k->n = 0;
        } else {
            const char *id = ((SxProgram *) sx_tree_data(M.tree, r))->id;
            if (sx_tree_depth(M.tree, r) == 0 || !c->n_cats)
                c->top[c->n_top++] = strdup(id);
            else
                c->cats[c->n_cats - 1].ids[c->cats[c->n_cats - 1].n++] = strdup(id);
        }
    }
    int kept = 0;                       /* a category still empty isn't saved */
    for (int k = 0; k < c->n_cats; k++) {
        if (c->cats[k].n)
            c->cats[kept++] = c->cats[k];
        else
            free(c->cats[k].name), free(c->cats[k].ids);
    }
    c->n_cats = kept;
    c->has_layout = 1;
    for (int i = c->n_icon - 1; i >= 0; i--) {   /* a category that's gone: its icon too */
        int there = 0;
        for (int k = 0; k < c->n_cats && !there; k++)
            there = !strcmp(c->cats[k].name, c->icon_cat[i]);
        if (!there)
            conf_set_cat_icon(c, c->icon_cat[i], NULL);
    }
    /* for the old way too: shown = everything in it, pinned = the loose ones */
    free_list(c->shown, c->n_shown);
    free_list(c->pinned, c->n_pinned);
    c->shown = calloc((size_t) n + 1, sizeof *c->shown);
    c->pinned = calloc((size_t) c->n_top + 1, sizeof *c->pinned);
    c->n_shown = 0;
    for (int r = 0; r < n; r++)
        if (!sx_tree_is_group(M.tree, r))
            c->shown[c->n_shown++] = strdup(((SxProgram *) sx_tree_data(M.tree, r))->id);
    for (c->n_pinned = 0; c->n_pinned < c->n_top; c->n_pinned++)
        c->pinned[c->n_pinned] = strdup(c->top[c->n_pinned]);
    c->n_loose = c->n_tools = c->n_session = 0;  /* the bottom as it stands under the line */
    int *into = c->loose, *nn = &c->n_loose;
    for (int r = 0; r < sx_tree_count(M.bottom); r++) {
        void *d = sx_tree_data(M.bottom, r);
        if (sx_tree_is_group(M.bottom, r)) {
            int t = d == (void *) TOOLS_KEY;
            into = t ? c->in_tools : c->in_session;
            nn = t ? &c->n_tools : &c->n_session;
        } else if (sx_tree_depth(M.bottom, r) == 0) {
            c->loose[c->n_loose++] = (int) (intptr_t) d - 1;
        } else {
            into[(*nn)++] = (int) (intptr_t) d - 1;
        }
    }
    int ok = conf_save(c);
    snprintf(msg, (size_t) len, "%s", ok ? _("Saved to ~/.config/slynx/nav.conf: the menu uses it now.")
                                          : _("Couldn't write ~/.config/slynx/nav.conf."));
    return ok;
}

const SysPage page_menu = {
    .area = N_("Desktop"), .name = N_("slynxnav"), .id = "desktop/slynxnav",
    .words = "menu programs categories slynxnav pinned applications launcher order sort drag new",
    .about = "slynxnav, the menu on a right click on the desktop. Tick or drag programs into your menu, "
                "sort it by dragging, right click for categories.",

    .build = build, .load = load, .apply = apply,
};
