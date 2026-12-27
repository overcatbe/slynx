/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → slynxnav: the menu, built the way it will look.
 *
 * Left, every installed program, in the category its .desktop file names; ticked = in your menu.
 * Right, your menu as slynxnav shows it, in any order: programs, categories with theirs, separators, and
 * the menu's own rows (slynxsys, Run … Create file, Lock screen … Shut down, Show all, Nav settings…), which can
 * go anywhere but never out of the menu (sx_tree_set_keep; lib/w_tree.c).
 *
 *   tick, untick or drag a program from the left   it goes into the menu or out of it
 *   drag inside the menu (Alt + ↑ ↓ too)           reorder, into a category, out to the top; a category
 *                                                 into another (one level: not one that has its own)
 *   right click in the menu                       New category (not on a program inside one), New category
 *                                                 in "Games"… (on a category at the top), Rename, Icon…, Remove from menu (a category
 *                                                 with its programs; Ctrl / Shift + click marks
 *                                                 several, Delete removes them too). Removed means
 *                                                 out of the menu: the programs stay installed; the
 *                                                 menu's own rows in a category stay where it was
 *   Add separator                                 under the row clicked, in its category; at the end
 *                                                 on empty space. Remove separator on one
 *   ▸ / ▾ (← →)                                    fold a category (they start folded)
 *
 * Rename… and Icon… on a program: the name in the menu only ([program-names] in nav.conf; the left side keeps
 * the program's own), the icon in SX_PROGRAM_ICONS' settings, for the menu and the bar's launchers.
 *
 * A category whose last program leaves goes by itself (a new one stays until something was in
 * it; still empty at Apply, it isn't saved).
 *
 * A program installed since you last looked has a ★, on its category too; the ★ goes once you've
 * opened that category. What has been seen is kept in ~/.local/state/slynx/nav-known straight away
 * (it isn't a setting: no Apply). The first time, everything installed counts as seen.
 *
 * Icon… on a category: slynx's icons to choose from, in groups (useful, funny, weather, sport, music,
 * nature, animals, the fun languages' …), or As it comes (the usual
 * one); [category-icons] in nav.conf, shown when "Icons in the menu" is on.
 *
 * Apply writes [layout] into ~/.config/slynx/nav.conf (apps/nav/conf.c, older files are read there too); the
 * menu reads it every time it opens. Programs no longer installed drop out on the next Apply. */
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
    char **known;              /* programs already seen (★ for the others) */
    int n_known;
    int menu_row;               /* the row the right click was on, for its answers */
    int new_inside;             /* New category in "…": inside the category at menu_row */
    char rename_id[256];        /* the program Rename… is for */
    char **icon_id, **icon_pick;    /* programs' icons chosen, saved with Apply; "": as it comes */
    int n_picks;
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
static char OWN[N_NAV_KEYS];            /* an own row's data in the tree: its place in here */

static int own_key(int row)             /* NAV_RUN …; only for a kept row */
{
    return (int) ((char *) sx_tree_data(M.tree, row) - OWN);
}

static int is_app(int row)
{
    return !sx_tree_is_group(M.tree, row) && !sx_tree_is_rule(M.tree, row) && !sx_tree_is_kept(M.tree, row);
}

/* the row a new category of programs goes under: the last one at the top with programs in it, else the
 * last program on its own (and the separator after it), else the first separator; -1 the end */
static int new_place(void)
{
    int top = -1, cat = -1, app = -1, rule = -1, n = sx_tree_count(M.tree);
    for (int r = 0; r < n; r++) {
        int d = sx_tree_depth(M.tree, r);
        if (d == 0)
            top = r;
        if (is_app(r) && d)
            cat = top;
        else if (is_app(r))
            app = r;
        else if (sx_tree_is_rule(M.tree, r) && d == 0 && rule < 0)
            rule = r;
    }
    if (cat >= 0)
        return cat;
    return app < 0 ? rule : sx_tree_is_rule(M.tree, app + 1) ? app + 1 : app;
}

static SxProgram *app_by_id(const char *id)
{
    for (int i = 0; i < M.n_apps; i++)
        if (!strcmp(M.apps[i]->id, id))
            return M.apps[i];
    return NULL;
}

static const char *menu_name(const SxProgram *a)    /* in the menu: your own name for it, else its own */
{
    const char *own = conf_program_name(&M.conf, a->id);
    return own ? own : a->name;
}

static void ticks_follow(void)          /* ticked on the left = in the menu on the right */
{
    for (int i = 0; i < sx_fold_count(M.fold); i++)
        sx_fold_set_checked(M.fold, i, sx_tree_find(M.tree, sx_fold_data(M.fold, i)) >= 0);
}

static void add_to_menu(SxProgram *a)   /* at the end of its own category (a new one: under your last) */
{
    if (sx_tree_find(M.tree, a) >= 0)
        return;
    const char *cat = SX_CATEGORIES[a->cat];
    int g = sx_tree_find_group(M.tree, cat);
    if (g < 0) {
        int under = new_place(), first = sx_tree_is_rule(M.tree, under);
        g = sx_tree_insert_group(M.tree, under, cat, NULL);
        if (first && g + 1 < sx_tree_count(M.tree) && !sx_tree_is_rule(M.tree, g + 1))
            sx_tree_insert_rule(M.tree, g);     /* the first one: not stuck to what comes after */
    }
    sx_tree_add_item(M.tree, g, menu_name(a), a);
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
    (void) data;
    ticks_follow();
    form_changed(M.form);
    sx_window_relayout(w->win);         /* more or fewer rows: the list as tall as they need */
}

/* a name dragged from the left: a line in the menu shows where; let go there, it goes there */
static void on_drag(SxWidget *w, int item, int wx, int wy, int drop, void *data)
{
    (void) data;
    SxProgram *a = sx_fold_data(w, item);
    if (!drop) {
        sx_tree_drop_hint(M.tree, wx, wy, menu_name(a));
        return;
    }
    int r = sx_tree_find(M.tree, a);
    if (r >= 0)
        sx_tree_drop_move(M.tree, r, wx, wy);
    else
        sx_tree_drop_new(M.tree, wx, wy, menu_name(a), a);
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
static void trim_name(char *name)       /* in place */
{
    char *n = name;
    while (*n == ' ')
        n++;
    memmove(name, n, strlen(n) + 1);
    for (char *e = name + strlen(name); e > name && e[-1] == ' ';)
        *--e = 0;
}

static int name_ok(char *name)          /* trimmed in place; something a category can be called */
{
    trim_name(name);
    return *name && !strpbrk(name, "=[]\n\r");
}

static int top_row(int row)             /* the row at the top a row is in (or is), -1 none */
{
    while (row >= 0 && row < sx_tree_count(M.tree) && sx_tree_depth(M.tree, row) > 0)
        row--;
    return row < sx_tree_count(M.tree) ? row : -1;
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
    int g = sx_tree_find_group(M.tree, name), in = M.new_inside ? top_row(M.menu_row) : -1;
    if (g < 0)
        g = in >= 0 ? sx_tree_add_subgroup(M.tree, in, name, NULL, 1)
                    : sx_tree_insert_group(M.tree, top_row(M.menu_row), name, NULL);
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

/* a program: Cancel, As it comes (only when it has a name of yours), Rename. An empty field, or the program's own
 * name: as it comes too */
static void rename_program_answer(int button, const char *text, void *data)
{
    (void) data;
    if (button < 1 || !sys_form_is(M.form, M.token))
        return;
    SxProgram *a = app_by_id(M.rename_id);
    int r = a ? sx_tree_find(M.tree, a) : -1;
    if (r < 0)
        return;
    int usual = button == 1 && conf_program_name(&M.conf, a->id);
    char *name = strdup(!usual && text ? text : "");
    for (char *p = name; *p; p++)       /* one line in nav.conf */
        if (*p == '\n' || *p == '\r' || *p == '\t')
            *p = ' ';
    trim_name(name);
    conf_set_program_name(&M.conf, a->id, strcmp(name, a->name) ? name : NULL);
    free(name);
    sx_tree_set_label(M.tree, r, menu_name(a));
    on_tree(M.tree, NULL);
}

static void ask_rename_program(const SxProgram *a)
{
    const char *const B[] = { _("Cancel"), _("Rename") }, *const B3[] = { _("Cancel"), _("As it comes"), _("Rename") };
    int own = conf_program_name(&M.conf, a->id) != NULL;
    snprintf(M.rename_id, sizeof M.rename_id, "%s", a->id);
    sx_ask_text(sys_app(), form_window(M.form), _("Rename program"), _("Its name in the menu:"), menu_name(a), -1,
                own ? B3 : B, own ? 3 : 2, rename_program_answer, NULL);
}

/* ---- a program's icon: chosen here, saved with Apply ---- */
static const char *program_icon_now(const char *id)    /* the slynx icon chosen for it, NULL none */
{
    for (int i = 0; i < M.n_picks; i++)
        if (!strcmp(M.icon_id[i], id))
            return *M.icon_pick[i] ? M.icon_pick[i] : NULL;
    char key[64];
    sx_program_icon_key(id, key, sizeof key);
    return *key ? sx_setting_get(SX_PROGRAM_ICONS, key) : NULL;
}

static void program_icon_pick(const char *id, const char *icon)    /* NULL: as it comes */
{
    int i = 0;
    while (i < M.n_picks && strcmp(M.icon_id[i], id))
        i++;
    if (i == M.n_picks) {
        M.icon_id = realloc(M.icon_id, (size_t) (i + 1) * sizeof *M.icon_id);
        M.icon_pick = realloc(M.icon_pick, (size_t) (i + 1) * sizeof *M.icon_pick);
        M.icon_id[i] = strdup(id);
        M.n_picks++;
    } else {
        free(M.icon_pick[i]);
    }
    M.icon_pick[i] = strdup(icon ? icon : "");
}

static void program_icons_forget(void)
{
    for (int i = 0; i < M.n_picks; i++) {
        free(M.icon_id[i]);
        free(M.icon_pick[i]);
    }
    M.n_picks = 0;
}

static int program_icons_save(void)     /* and told: slynxbar draws its launchers anew */
{
    if (!M.n_picks)
        return 1;
    for (int i = 0; i < M.n_picks; i++) {
        char key[64];
        sx_program_icon_key(M.icon_id[i], key, sizeof key);
        if (*key && *M.icon_pick[i])
            sx_setting_put(SX_PROGRAM_ICONS, key, M.icon_pick[i]);
        else if (*key)
            sx_setting_remove(SX_PROGRAM_ICONS, key);
    }
    if (!sx_settings_save(sys_app(), SX_PROGRAM_ICONS))
        return 0;
    program_icons_forget();
    return 1;
}

/* ---- Icon… : a category's own icon or a program's, from slynx's icons in groups (tools/icons/draw.py: CATS, NAV, the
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
static char ICON_FOR[256];              /* the category it's for; ICON_APP: the program's desktop id */
static int ICON_APP;

static void icon_gone(SysDialog *d, void *data)
{
    (void) d; (void) data;
    ICON_DLG = NULL;
}

static void icon_set(const char *icon)
{
    if (!sys_form_is(M.form, M.token) || (!ICON_APP && sx_tree_find_group(M.tree, ICON_FOR) < 0))
        return;
    if (ICON_APP)
        program_icon_pick(ICON_FOR, icon);
    else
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
    ICON_APP = is_app(row);
    snprintf(ICON_FOR, sizeof ICON_FOR, "%s", ICON_APP ? ((SxProgram *) sx_tree_data(M.tree, row))->id
                                                       : sx_tree_label(M.tree, row));
    char title[160];
    snprintf(title, sizeof title, _("Icon for “%s”"), sx_tree_label(M.tree, row));
    ICON_DLG = sys_dialog_new(title, NULL, 510, 420, icon_gone, NULL);   /* ten icons a row */
    SysForm *f = sys_dialog_form(ICON_DLG);
    SxWindow *win = form_window(f);
    form_text(f, ICON_APP ? N_("Shown on the bar's launchers, and in the menu when “Icons in the menu” is on. Apply saves it.")
                          : N_("Shown in the menu when “Icons in the menu” is on. Apply saves it."));
    const char *now = ICON_APP ? program_icon_now(ICON_FOR) : conf_cat_icon(&M.conf, ICON_FOR);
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

enum { MA_NEW, MA_NEW_IN, MA_RENAME, MA_ICON, MA_REMOVE, MA_RULE };       /* MA_REMOVE: what is marked, or the row clicked */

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
    case MA_NEW_IN:
        M.new_inside = (int) (long) data == MA_NEW_IN;
        ask_new();
        break;
    case MA_RENAME: {
        if (is_app(r)) {
            ask_rename_program(sx_tree_data(M.tree, r));
            break;
        }
        const char *const B[] = { _("Cancel"), _("Rename") };
        sx_ask_text(sys_app(), form_window(M.form), _("Rename category"), _("Its name:"), sx_tree_label(M.tree, r), -1,
                    B, 2, rename_answer, NULL);
        break;
    }
    case MA_ICON:
        ask_icon(r);
        break;
    case MA_REMOVE:
        sx_tree_remove_marked(M.tree, r);     /* out of the menu only: still installed, unticked on the left;
                                             * a category's own rows stay, where it was */
        on_tree(M.tree, NULL);
        break;
    case MA_RULE:
        sx_tree_select(M.tree, sx_tree_insert_rule(M.tree, r));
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
    if (r >= 0 && sx_tree_is_rule(w, r) && marked <= 1) {
        sx_menu_add(m, _("Remove separator"), menu_do, (void *) MA_REMOVE);
        sx_menu_add_separator(m);
    } else if (marked > 1) {
        char t[64];
        snprintf(t, sizeof t, ngettext("Remove %d from the menu", "Remove %d from the menu", (unsigned long) marked),
                 marked);
        sx_menu_add(m, t, menu_do, (void *) MA_REMOVE);
        sx_menu_add_separator(m);
    } else if (r >= 0 && sx_tree_is_group(w, r)) {
        sx_menu_add(m, _("Rename…"), menu_do, (void *) MA_RENAME);
        sx_menu_add(m, _("Icon…"), menu_do, (void *) MA_ICON);
        sx_menu_add(m, sx_tree_group_size(w, r) ? _("Remove group") : _("Remove from the menu"),
                    menu_do, (void *) MA_REMOVE);
        sx_menu_add_separator(m);
    } else if (r >= 0 && !sx_tree_is_kept(w, r)) {
        sx_menu_add(m, _("Rename…"), menu_do, (void *) MA_RENAME);
        sx_menu_add(m, _("Icon…"), menu_do, (void *) MA_ICON);
        sx_menu_add(m, _("Remove from the menu"), menu_do, (void *) MA_REMOVE);
        sx_menu_add_separator(m);
    }
    /* a new category at the top: not offered on a program inside one, where it looked like it
     * would go in there. On a category at the top: one inside it too (one level only) */
    if (r < 0 || sx_tree_depth(w, r) < 1 || marked > 1)
        sx_menu_add(m, _("New category…"), menu_do, (void *) MA_NEW);
    if (marked <= 1 && r >= 0 && sx_tree_is_group(w, r) && sx_tree_depth(w, r) == 0) {
        char t[160];
        /* TRANSLATORS: %s is a category of the menu: a new category goes inside it */
        snprintf(t, sizeof t, _("New category in \u201c%.60s\u201d\u2026"), sx_tree_label(w, r));
        sx_menu_add(m, t, menu_do, (void *) MA_NEW_IN);
    }
    if (marked <= 1)
        sx_menu_add(m, _("Add separator"), menu_do, (void *) MA_RULE);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void on_new_button(SxWidget *w, void *data)
{
    (void) w; (void) data;
    M.new_inside = 0;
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

/* the menu's rows as nav.conf has them (conf_rows); the categories folded */
static void fill_tree(void)
{
    sx_tree_clear(M.tree);
    int g = -1, sg = -1;                /* the category at the top a row is in, and the one inside it */
    for (int i = 0; i < M.conf.n_rows; i++) {
        const NavRow *b = &M.conf.rows[i];
        if (b->kind == ROW_CAT && b->depth == 0) {
            g = sx_tree_add_group(M.tree, b->id, NULL);
            sg = -1;
            continue;
        }
        if (b->kind == ROW_CAT) {
            sg = sx_tree_add_subgroup(M.tree, g, b->id, NULL, 0);
            continue;
        }
        if (b->depth < 2)
            sg = -1;
        int into = b->depth == 0 ? -1 : b->depth == 2 ? sg : g;
        SxProgram *a = b->kind == ROW_APP ? app_by_id(b->id) : NULL;
        if (b->kind == ROW_SEP)
            sx_tree_add_rule(M.tree, into);
        else if (b->kind == ROW_KEY)
            sx_tree_set_keep(M.tree, sx_tree_add_item(M.tree, into, _(NAV_LABEL[b->key]), &OWN[b->key]), 1);
        else if (a && sx_tree_find(M.tree, a) < 0)
            sx_tree_add_item(M.tree, into, menu_name(a), a);
    }
}

static void load(SysForm *f)
{
    (void) f;
    program_icons_forget();
    conf_load(&M.conf);
    if (M.apps)
        sx_programs_free(M.apps, M.n_apps);
    M.apps = sx_programs_load(&M.n_apps);
    known_load();
    conf_rows(&M.conf, M.apps, M.n_apps);
    fill_fold();
    fill_tree();
    ticks_follow();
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
    form_fill(f, M.fold, 300, 0);      /* every header, and as much of the open one as the window has */
    form_column(f, 1);                  /* every program left, your menu right */
    form_heading(f, N_("Your menu"));
    SxWidget *icons = sx_toggle_new(win, _("Icons in the menu"), sx_setting_bool("nav", "icons", 0));
    sx_widget_on_change(icons, on_icons, NULL);
    form_line_left(f, &icons, 1);
    M.newcat = sx_button_new(win, _("New category…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.newcat, on_new_button, NULL);
    form_line_left(f, &M.newcat, 1);
    M.tree = sx_tree_new(win);
    sx_tree_nested(M.tree, 1);
    sx_widget_on_change(M.tree, on_tree, NULL);
    sx_tree_on_menu(M.tree, on_menu, NULL);
    form_fill(f, M.tree, 300, 0);
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    Conf *c = &M.conf;
    conf_rows_free(c);
    for (int r = 0; r < sx_tree_count(M.tree); r++) {   /* the menu as it stands */
        int d = sx_tree_depth(M.tree, r);
        if (sx_tree_is_group(M.tree, r))
            conf_row_add(c, d, ROW_CAT, 0, sx_tree_label(M.tree, r));
        else if (sx_tree_is_rule(M.tree, r))
            conf_row_add(c, d, ROW_SEP, 0, NULL);
        else if (sx_tree_is_kept(M.tree, r))
            conf_row_add(c, d, ROW_KEY, own_key(r), NULL);
        else
            conf_row_add(c, d, ROW_APP, 0, ((SxProgram *) sx_tree_data(M.tree, r))->id);
    }
    for (int i = c->n_icon - 1; i >= 0; i--)    /* a category that's gone: its icon too */
        if (sx_tree_find_group(M.tree, c->icon_cat[i]) < 0)
            conf_set_cat_icon(c, c->icon_cat[i], NULL);
    for (int i = c->n_name - 1; i >= 0; i--) {  /* a program that's gone: its name too */
        SxProgram *a = app_by_id(c->name_id[i]);
        if (!a || sx_tree_find(M.tree, a) < 0)
            conf_set_program_name(c, c->name_id[i], NULL);
    }
    int ok = conf_save(c);
    if (ok && !program_icons_save()) {
        snprintf(msg, (size_t) len, _("Couldn't save %s."), "~/.config/slynx/" SX_PROGRAM_ICONS);
        return 0;
    }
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
