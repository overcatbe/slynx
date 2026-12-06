/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Input: keyboard, mouse and touchpad, as tabs.
 *
 * What X has now is read through XKB and xinput (../input.c); a change takes effect at once, so
 * you feel it while you try; Apply keeps it in ~/.config/slynx/input, and the session sets it at
 * every login. Revert goes back to what was kept. */
#include "../sys.h"
#include "../input.h"
#include "../xkb.h"
#include "../xkbdlg.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define ROWS 4                      /* layouts to switch between */
#define OWN 8                       /* your own layouts listed */
#define ENTRIES 1600                /* every layout (X has ~100) */
enum { G_ROW = 1, G_OWN = G_ROW + ROWS, G_NOOWN = G_OWN + OWN };

enum { TAB_KEYBOARD = 1, TAB_MOUSE = 2, TAB_TOUCHPAD = 3 };
static int TAB = TAB_KEYBOARD;

static struct {
    SysForm *form;
    Input in;
    SxWidget *tabs, *delay, *rate, *mspeed, *tp_on, *tp_tap, *tp_nat, *tspeed;
    /* the layouts: rows, one layout name each */
    XkbLayout *all;                 /* yours first, then X's */
    int n_all;
    const char **all_names;
    char lay[ROWS][32];
    int n_rows;
    SxWidget *l_dd[ROWS], *up[ROWS], *down[ROWS], *rm[ROWS], *add;
    /* your own layouts */
    char own[OWN][32];
    int n_own;
    char deleting[32];
    long long deleting_at;          /* ms: the confirm counts only after a moment (no double click) */
    int row_missing[ROWS];          /* the row's dropdown has the "(missing)" entry at its end */
    char missing[ROWS][80];
    long long stamp;                /* ~/.config/xkb/symbols when the lists were read */
    SxWidget *o_name[OWN], *o_edit[OWN], *o_del[OWN], *o_new;
} P;

static void show_own(void)
{
    P.n_own = xkb_own(P.own, OWN);
    for (int k = 0; k < OWN; k++) {
        int on = k < P.n_own;
        form_show_group(P.form, G_OWN + k, on);
        if (!on)
            continue;
        sx_label_set(P.o_name[k], P.own[k]);
        char ask[80];
        snprintf(ask, sizeof ask, _("Delete %s?"), P.own[k]);
        sx_button_set_text(P.o_del[k], !strcmp(P.deleting, P.own[k]) ? ask : _("Delete"));
    }
    form_show_group(P.form, G_NOOWN, P.n_own == 0);
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void refresh(void);

static void on_own(SxWidget *w, void *data)
{
    (void) data;
    if (w == P.o_new) {
        xkb_new_open();
        return;
    }
    for (int k = 0; k < P.n_own; k++) {
        if (w == P.o_edit[k]) {
            P.deleting[0] = 0;
            xkb_edit_open(P.own[k]);
        } else if (w == P.o_del[k]) {
            if (strcmp(P.deleting, P.own[k])) {
                snprintf(P.deleting, sizeof P.deleting, "%s", P.own[k]);
                P.deleting_at = now_ms();
                char msg[200];
                snprintf(msg, sizeof msg, _("Press \"Delete %s?\" to delete its file."), P.own[k]);
                sys_status(msg);
            } else if (now_ms() - P.deleting_at >= 500) {   /* a double click isn't a yes */
                char msg[200];
                snprintf(msg, sizeof msg, xkb_remove(P.own[k]) ? _("%s deleted.") : _("Couldn't delete %s."), P.own[k]);
                sys_status(msg);
                P.deleting[0] = 0;
                refresh();                      /* the lists without it; the rows as they are */
                return;
            }
        }
    }
    show_own();
}

/* "us_at,us_at_game" into rows, and back */
static void split(void)
{
    char l[128];
    snprintf(l, sizeof l, "%s", P.in.layout);
    P.n_rows = 0;
    for (char *lp = l; lp && P.n_rows < ROWS;) {
        char *lc = strchr(lp, ',');
        if (lc)
            *lc = 0;
        snprintf(P.lay[P.n_rows], sizeof P.lay[0], "%.31s", lp);
        if (*P.lay[P.n_rows])
            P.n_rows++;
        lp = lc ? lc + 1 : NULL;
    }
    if (!P.n_rows) {
        snprintf(P.lay[0], sizeof P.lay[0], "us");
        P.n_rows = 1;
    }
}

static void join(void)
{
    size_t a = 0;
    P.in.layout[0] = 0;
    for (int i = 0; i < P.n_rows; i++)
        a += (size_t) snprintf(P.in.layout + a, sizeof P.in.layout - a, "%s%s", i ? "," : "", P.lay[i]);
}

/* the entry for a layout name */
static int layout_index(const char *name)
{
    for (int i = 0; i < P.n_all; i++)
        if (!strcmp(P.all[i].name, name))
            return i;
    return -1;
}

/* the rows show P.lay */
static void show_rows(void)
{
    for (int k = 0; k < ROWS; k++) {
        int on = k < P.n_rows;
        form_show_group(P.form, G_ROW + k, on);
        if (!on)
            continue;
        int li = layout_index(P.lay[k]);
        if (li < 0) {                   /* its file is gone: said so, not another layout shown */
            snprintf(P.missing[k], sizeof P.missing[k], _("%s (missing)"), P.lay[k]);
            P.all_names[P.n_all] = P.missing[k];
            sx_dropdown_set_items(P.l_dd[k], P.all_names, P.n_all + 1, P.n_all);
            P.all_names[P.n_all] = NULL;
            P.row_missing[k] = 1;
        } else {
            if (P.row_missing[k])
                sx_dropdown_set_items(P.l_dd[k], P.all_names, P.n_all, li);
            P.row_missing[k] = 0;
            sx_dropdown_set(P.l_dd[k], li);
        }
        sx_widget_disable(P.up[k], k == 0);
        sx_widget_disable(P.down[k], k == P.n_rows - 1);
        sx_widget_disable(P.rm[k], P.n_rows == 1);
    }
    sx_widget_disable(P.add, P.n_rows >= ROWS);
}

static Display *dpy(void)
{
    return form_window(P.form)->app->dpy;
}

/* the controls show P.in */
static void show(void)
{
    split();
    show_rows();
    show_own();
    sx_slider_set(P.delay, P.in.repeat_delay);
    sx_slider_set(P.rate, P.in.repeat_rate);
    sx_slider_set(P.mspeed, P.in.mouse_speed);
    if (P.tp_on) {
        sx_check_set(P.tp_on, P.in.touchpad);
        sx_check_set(P.tp_tap, P.in.tap);
        sx_check_set(P.tp_nat, P.in.natural);
        sx_slider_set(P.tspeed, P.in.touchpad_speed);
    }
}

static void add_menu(void);

/* every change at once: you feel it while you try */
static void on_change(SxWidget *w, void *data)
{
    (void) data;
    int layouts = 0;
    for (int k = 0; k < ROWS; k++) {
        char t[48];
        if (w == P.l_dd[k] && sx_dropdown_get(w) < P.n_all) {
            snprintf(P.lay[k], sizeof P.lay[0], "%s", P.all[sx_dropdown_get(w)].name);
            layouts = 1;
        } else if ((w == P.up[k] && k > 0) || (w == P.down[k] && k < P.n_rows - 1)) {
            int o = w == P.up[k] ? k - 1 : k + 1;       /* the two swap places */
            memcpy(t, P.lay[o], sizeof P.lay[0]);
            memcpy(P.lay[o], P.lay[k], sizeof P.lay[0]);
            memcpy(P.lay[k], t, sizeof P.lay[0]);
            layouts = 1;
        } else if (w == P.rm[k] && P.n_rows > 1) {
            for (int i = k; i < P.n_rows - 1; i++)
                memcpy(P.lay[i], P.lay[i + 1], sizeof P.lay[0]);
            P.n_rows--;
            layouts = 1;
        }
    }
    if (w == P.add && P.n_rows < ROWS) {
        add_menu();                     /* you pick it; nothing copied */
        return;
    }
    if (layouts) {
        join();
        input_apply_layout(dpy(), &P.in);
        show_rows();
    } else if (w == P.delay || w == P.rate) {
        P.in.repeat_delay = sx_slider_get(P.delay);
        P.in.repeat_rate = sx_slider_get(P.rate);
        input_apply_keyboard(dpy(), &P.in);
    } else {
        P.in.mouse_speed = sx_slider_get(P.mspeed);
        if (P.tp_on) {
            P.in.touchpad = sx_check_get(P.tp_on);
            P.in.tap = sx_check_get(P.tp_tap);
            P.in.natural = sx_check_get(P.tp_nat);
            P.in.touchpad_speed = sx_slider_get(P.tspeed);
        }
        int was_off = w == P.tp_on && P.in.touchpad;
        input_apply_pointers(&P.in);
        if (was_off) {              /* just switched on: now X shows its tap, scrolling and speed */
            Input now;
            input_read(dpy(), &now);
            P.in.tap = now.tap, P.in.natural = now.natural, P.in.touchpad_speed = now.touchpad_speed;
            show();
        }
    }
    form_changed(P.form);
}

static void on_tab(SxWidget *w, void *data)
{
    (void) data;
    TAB = sx_tabs_get(w) + 1;
    form_show_tab(P.form, TAB);
}

/* ~/.config/xkb/symbols: its newest change, a file added, removed or saved */
static long long own_stamp(void)
{
    char dir[1100], path[1400];
    snprintf(dir, sizeof dir, "%s/symbols", xkb_user_dir());
    struct stat st;
    if (stat(dir, &st))
        return 0;
    long long t = st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
    DIR *d = opendir(dir);
    if (!d)
        return t;
    struct dirent *e;
    while ((e = readdir(d)))
        if (e->d_name[0] != '.') {
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            if (!stat(path, &st) && st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec > t)
                t = st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
        }
    closedir(d);
    return t;
}

/* every layout there is, by name: yours first, then X's */
static void read_layouts(void)
{
    free(P.all);
    free(P.all_names);
    P.stamp = own_stamp();
    XkbLayout *lay = calloc(XKB_MAX_LAYOUTS, sizeof *lay);
    int n = xkb_layouts(lay, XKB_MAX_LAYOUTS);
    P.all = calloc(ENTRIES, sizeof *P.all);
    P.n_all = 0;
    for (int i = 0; i < n && P.n_all < ENTRIES; i++)
        if (lay[i].own)
            P.all[P.n_all++] = lay[i];
    for (int i = 0; i < n && P.n_all < ENTRIES; i++)
        if (!lay[i].own)
            P.all[P.n_all++] = lay[i];
    free(lay);
    P.all_names = calloc((size_t) P.n_all + 1, sizeof *P.all_names);
    for (int i = 0; i < P.n_all; i++)
        P.all_names[i] = P.all[i].desc;
}

/* a row's choice: yours, a line, X's */
static SxWidget *PICKING;

static void on_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int i = (int) (long) data;
    if (PICKING && PICKING == P.add) {  /* Add a layout: a new row with it */
        if (P.n_rows >= ROWS || i < 0 || i >= P.n_all)
            return;
        snprintf(P.lay[P.n_rows], sizeof P.lay[0], "%s", P.all[i].name);
        P.n_rows++;
        join();
        input_apply_layout(dpy(), &P.in);
        show_rows();
        sx_window_relayout(form_window(P.form));
        form_changed(P.form);
    } else if (PICKING) {
        sx_dropdown_pick(PICKING, i);
    }
}

static SxMenu *layout_menu(SxWidget *w, void *data)
{
    (void) data;
    PICKING = w;
    SxApp *a = w->win->app;
    SxMenu *m = sx_menu_new(a);
    int i = 0;
    for (; i < P.n_all && P.all[i].own; i++)
        sx_menu_add(m, P.all[i].desc, on_pick, (void *) (long) i);
    if (i && i < P.n_all)
        sx_menu_add_separator(m);
    for (; i < P.n_all; i++)
        sx_menu_add(m, P.all[i].desc, on_pick, (void *) (long) i);
    return m;
}

/* Add a layout: the same menu, under the button; a pick makes the row */
static SxMenu *ADD_MENU;

static void add_menu(void)
{
    SxWidget *w = P.add;
    SxApp *a = w->win->app;
    sx_menu_free(ADD_MENU);             /* the last one is closed by now */
    ADD_MENU = layout_menu(w, NULL);
    int rx, ry;
    Window child;
    XTranslateCoordinates(a->dpy, w->win->win, a->root, w->x, w->y + w->h + sx_px(a, 2), &rx, &ry, &child);
    sx_menu_popup(ADD_MENU, rx, ry, 0);
}

/* the lists read again (a layout of yours added or deleted); the rows stay as they are */
static void refresh(void)
{
    read_layouts();
    for (int k = 0; k < ROWS; k++) {
        sx_dropdown_set_items(P.l_dd[k], P.all_names, P.n_all, 0);
        P.row_missing[k] = 0;
    }
    show_rows();
    show_own();
    sx_window_relayout(form_window(P.form));
}

/* back in the window: a layout of yours added, removed or changed meanwhile shows at once */
static void focus(SysForm *f)
{
    (void) f;
    if (own_stamp() != P.stamp)
        refresh();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    free(P.all);                    /* the last time's lists */
    free(P.all_names);
    memset(&P, 0, sizeof P);
    PICKING = NULL;
    P.form = f;
    input_read(win->app->dpy, &P.in);
    static const char *const TABS[] = { N_("Keyboard"), N_("Mouse"), N_("Touchpad") };
    TAB = sys_page_tab_index(TABS, 3, TAB - 1) + 1;          /* a link to one of them (the docs) */
    P.tabs = sx_tabs_new(win, TABS, 3, TAB - 1);
    sx_widget_on_change(P.tabs, on_tab, NULL);
    form_header(f, P.tabs);         /* the tabs stay put; what's under them scrolls */

    form_tab(f, TAB_KEYBOARD);
    form_heading(f, N_("Your own layouts"));
    for (int k = 0; k < OWN; k++) {
        form_group(f, G_OWN + k);
        P.o_name[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        P.o_edit[k] = sx_button_new(win, _("Edit"), SX_BUTTON_NORMAL);
        P.o_del[k] = sx_button_new(win, _("Really delete?"), SX_BUTTON_NORMAL);
        sx_widget_on_change(P.o_edit[k], on_own, NULL);
        sx_widget_on_change(P.o_del[k], on_own, NULL);
        SxWidget *b[] = { P.o_edit[k], P.o_del[k] };
        form_item(f, P.o_name[k], b, 2);
    }
    form_group(f, G_NOOWN);
    form_text(f, N_("None yet. Your own start as another layout, and you change the keys you want."));
    form_group(f, 0);
    P.o_new = sx_button_new(win, _("Create new"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.o_new, on_own, NULL);
    form_line_left(f, &P.o_new, 1);     /* right under the list */
    form_heading(f, N_("Active layouts"));
    read_layouts();
    for (int k = 0; k < ROWS; k++) {
        form_group(f, G_ROW + k);
        P.l_dd[k] = sx_dropdown_new(win, P.all_names, P.n_all, 0);
        sx_dropdown_use_menu(P.l_dd[k], layout_menu, NULL);
        P.up[k] = sx_button_new(win, _("↑"), SX_BUTTON_NORMAL);
        P.down[k] = sx_button_new(win, _("↓"), SX_BUTTON_NORMAL);
        P.rm[k] = sx_button_new(win, _("Remove"), SX_BUTTON_NORMAL);
        SxWidget *row[] = { P.l_dd[k], P.up[k], P.down[k], P.rm[k] };
        form_line_left(f, row, 4);
        for (int i = 0; i < 4; i++)
            sx_widget_on_change(row[i], on_change, NULL);
    }
    form_group(f, 0);
    P.add = sx_button_new(win, _("Add a layout"), SX_BUTTON_NORMAL);
    sx_widget_on_change(P.add, on_change, NULL);
    form_line_left(f, &P.add, 1);
    form_column(f, 1);                  /* the right column, as in Appearance */
    form_heading(f, N_("Typing"));
    P.delay = sx_slider_new(win, 150, 1000, 660, "ms");
    form_row(f, N_("Repeat after"), P.delay);
    P.rate = sx_slider_new(win, 5, 60, 25, "/s");
    form_row(f, N_("Repeat speed"), P.rate);
    form_row(f, NULL, sx_entry_new(win, "", _("try it here: hold a key, ä ö ü …")));

    form_column(f, 0);
    form_tab(f, TAB_MOUSE);
    P.mspeed = sx_slider_new(win, -100, 100, 0, "");
    form_row(f, N_("Speed"), P.mspeed);
    form_text(f, N_("-100 slow … 0 as it comes … 100 fast (libinput's acceleration)."));

    form_tab(f, TAB_TOUCHPAD);
    if (P.in.has_touchpad) {
        P.tp_on = sx_check_new(win, _("On"), 1);
        P.tp_tap = sx_check_new(win, _("Tap to click"), 1);
        P.tp_nat = sx_check_new(win, _("Natural scrolling (the page follows your fingers)"), 0);
        P.tspeed = sx_slider_new(win, -100, 100, 0, "");
        form_row(f, NULL, P.tp_on);
        form_row(f, NULL, P.tp_tap);
        form_row(f, NULL, P.tp_nat);
        form_row(f, N_("Speed"), P.tspeed);
    } else {
        form_text(f, N_("No touchpad here."));
    }
    form_tab(f, 0);

    SxWidget *live[] = { P.delay, P.rate, P.mspeed, P.tp_on, P.tp_tap, P.tp_nat, P.tspeed };
    for (size_t i = 0; i < sizeof live / sizeof live[0]; i++)
        if (live[i])
            sx_widget_on_change(live[i], on_change, NULL);
}

/* opening the page: what X has, with what was kept over it; Revert: that again, and set it */
static void load(SysForm *f)
{
    int reverting = form_dirty(f);
    input_read(dpy(), &P.in);
    input_load(&P.in);
    if (reverting)
        input_apply(dpy(), &P.in);
    show();
    form_show_tab(f, TAB);
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    int ok = input_save(&P.in);
    snprintf(msg, (size_t) len, "%s", ok ? _("Kept in ~/.config/slynx/input, and set again at every login.")
                                          : _("Couldn't write ~/.config/slynx/input."));
    return ok;
}

const SysPage page_input = {
    .area = N_("System"), .name = N_("Input"), .id = "system/input",
    .words = "keyboard layout xkb repeat mouse speed touchpad trackpad tap natural scrolling input",
    .about = "Keyboard, mouse and touchpad. Changes take effect at once; Apply keeps them.",

    .build = build, .load = load, .apply = apply, .focus = focus,
    .own_tabs = 1,
};
