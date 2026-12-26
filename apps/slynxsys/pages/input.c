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
#include "pointer.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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
    SxWidget *ptr, *psize;
    SxPointerTheme themes[64];
    const char *theme_names[65];
    int n_themes;
    SxWidget *numlock[3];               /* Num Lock at login: Default, On, Off (Input.numlock 0 1 2) */
    SxWidget *capslock[3];              /* Caps Lock at login: the same (Input.capslock) */
    /* the layouts: rows, one layout name each */
    XkbLayout *all;                 /* yours first, then X's */
    int n_all;
    const char **all_names;
    char lay[ROWS][96];             /* "rs", "rs(latinunicodeyz)": a name (31) and a variant (47) */
    int n_rows;
    SxWidget *l_dd[ROWS], *up[ROWS], *down[ROWS], *rm[ROWS], *add;
    /* your own layouts */
    char own[OWN][32];
    int n_own;
    char deleting[32];
    long long deleting_at;          /* ms: the confirm counts only after a moment (no double click) */
    int row_missing[ROWS];          /* the row's dropdown has the "(missing)" entry at its end */
    char missing[ROWS][200];          /* the row's own entry: a variant in words, or "(missing)" */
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
        char label[160];                /* only in ~/.config/xkb: X can't load it until it's saved */
        snprintf(label, sizeof label, xkb_pending(P.own[k]) ? _("%s (not in X's folder yet: Edit, then Save)") : "%s",
                 P.own[k]);
        sx_label_set(P.o_name[k], label);
        char ask[80];
        snprintf(ask, sizeof ask, _("Delete %s?"), P.own[k]);
        sx_button_set_text(P.o_del[k], !strcmp(P.deleting, P.own[k]) ? ask : _("Delete"));
    }
    form_show_group(P.form, G_NOOWN, P.n_own == 0);
}

static void refresh(void);

/* Delete of one in X's folder: through slynx-roothelper, root's password */
static pid_t DEL_PID;
static char DEL_NAME[32];

static void del_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    DEL_PID = 0;
    char msg[400];
    if (code == 0)
        snprintf(msg, sizeof msg, _("%s deleted."), DEL_NAME);
    else
        sys_root_said(code, out ? out : "", "", _("Not deleted"), msg, sizeof msg);
    sys_status(msg);
    sys_go("system/input");             /* the lists as they are now */
}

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
                P.deleting_at = sx_now_ms();
                char msg[200];
                snprintf(msg, sizeof msg, _("Press \"Delete %s?\" to delete its file."), P.own[k]);
                sys_status(msg);
            } else if (sx_now_ms() - P.deleting_at >= 500) {   /* a double click isn't a yes */
                char msg[200];
                P.deleting[0] = 0;
                if (xkb_pending(P.own[k])) {    /* only in ~/.config/xkb: ours to delete */
                    snprintf(msg, sizeof msg, xkb_remove(P.own[k]) ? _("%s deleted.") : _("Couldn't delete %s."), P.own[k]);
                    sys_status(msg);
                    refresh();                  /* the lists without it; the rows as they are */
                    return;
                }
                if (DEL_PID) {
                    sys_status(_("Still deleting the last one."));
                    return;
                }
                const char *args[] = { "xkb-layout", "remove", P.own[k], NULL };
                snprintf(DEL_NAME, sizeof DEL_NAME, "%s", P.own[k]);
                DEL_PID = sys_root(args, NULL, del_done, NULL);
                if (DEL_PID < 0) {
                    DEL_PID = 0;
                    sys_status(_("Couldn't ask for the root password."));
                } else {
                    sys_status(_("Deleting from X's folder … (root password needed)"));
                }
                show_own();
                return;
            }
        }
    }
    show_own();
}

/* "my_keyboard,rs(yz)" into rows, and back */
static void split(void)
{
    char l[sizeof P.in.layout];
    snprintf(l, sizeof l, "%s", P.in.layout);
    P.n_rows = 0;
    for (char *lp = l; lp && P.n_rows < ROWS;) {
        char *lc = strchr(lp, ',');
        if (lc)
            *lc = 0;
        snprintf(P.lay[P.n_rows], sizeof P.lay[0], "%.95s", lp);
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

/* "rs(yz)": "Serbian (Cyrillic, ZE and ZHE swapped)" (X's words; ours: "my_keyboard · game"); 0 when
 * it isn't a variant there is */
static int variant_words(const char *code, char *out, size_t n)
{
    const char *o = strchr(code, '(');
    size_t cl = strlen(code);
    if (!o || cl < 3 || code[cl - 1] != ')')
        return 0;
    char name[48], var[48];
    snprintf(name, sizeof name, "%.*s", (int) (o - code), code);
    snprintf(var, sizeof var, "%.*s", (int) (cl - (size_t) (o - code) - 2), o + 1);
    int li = layout_index(name);
    if (li < 0)
        return 0;
    XkbVariant v[XKB_MAX_VARIANTS];
    int nv = xkb_variants(name, v, XKB_MAX_VARIANTS);
    for (int i = 1; i < nv; i++)
        if (!strcmp(v[i].name, var)) {
            if (!P.all[li].own)             /* X's say the language already: "English (US, intl., …)" */
                snprintf(out, n, "%s", v[i].desc);
            else
                snprintf(out, n, "%s · %s", P.all[li].desc, v[i].desc);
            return 1;
        }
    return 0;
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
        if (li < 0) {                   /* a variant ("rs(yz)") in words; its file gone: said so */
            if (!variant_words(P.lay[k], P.missing[k], sizeof P.missing[k]))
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
static const int SIZES[] = { 0, 16, 24, 32, 40, 48, 64, 80, 96 };
static const char *const SIZE_N[] = { N_("Default"), "16 px", "24 px", "32 px", "40 px", "48 px", "64 px", "80 px", "96 px" };
#define N_SIZES ((int) (sizeof SIZES / sizeof SIZES[0]))

static void show_pointer(void)
{
    int at = 0, sz = 0;
    for (int k = 0; k < P.n_themes; k++)
        if (!strcmp(P.themes[k].folder, P.in.pointer))
            at = k + 1;
    for (int k = 1; k < N_SIZES; k++)       /* a size of one's own in the file: the nearest below */
        if (P.in.pointer_size >= SIZES[k])
            sz = k;
    sx_dropdown_set(P.ptr, at);
    sx_dropdown_set(P.psize, sz);
}

static void show(void)
{
    show_pointer();
    split();
    show_rows();
    show_own();
    sx_slider_set(P.delay, P.in.repeat_delay);
    sx_slider_set(P.rate, P.in.repeat_rate);
    sx_slider_set(P.mspeed, P.in.mouse_speed);
    for (int k = 0; k < 3; k++) {
        sx_check_set(P.numlock[k], P.in.numlock == k);
        sx_check_set(P.capslock[k], P.in.capslock == k);
    }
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
        char t[sizeof P.lay[0]];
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
    } else if (w == P.numlock[0] || w == P.numlock[1] || w == P.numlock[2] || w == P.capslock[0] ||
               w == P.capslock[1] || w == P.capslock[2]) {
        for (int k = 0; k < 3; k++) {   /* only at login: nothing to try now */
            if (w == P.numlock[k] && sx_check_get(w))
                P.in.numlock = k;
            if (w == P.capslock[k] && sx_check_get(w))
                P.in.capslock = k;
        }
    } else if (w == P.ptr || w == P.psize) {
        int k = sx_dropdown_get(P.ptr);
        if (w == P.ptr)
            snprintf(P.in.pointer, sizeof P.in.pointer, "%s", k > 0 && k <= P.n_themes ? P.themes[k - 1].folder : "");
        else
            P.in.pointer_size = SIZES[sx_dropdown_get(P.psize)];
        input_apply_pointer(dpy(), &P.in);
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

/* a row's choice: yours, a line, X's; a layout with variants opens them beside it (▸): the layout
 * as it is first, then each variant. A pick is what setxkbmap -layout takes: "rs", "rs(yz)" */
static SxWidget *PICKING;
#define PICKS 2000
static char PICK[PICKS][96];            /* the menu's codes, by the number its items carry */
static int N_PICK;

static long pick_add(const char *code)
{
    if (N_PICK >= PICKS)
        return -1;
    snprintf(PICK[N_PICK], sizeof PICK[0], "%s", code);
    return N_PICK++;
}

static void on_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    long k = (long) data;
    if (k < 0 || k >= N_PICK || !PICKING)
        return;
    int row = -1;
    if (PICKING == P.add) {             /* Add a layout: a new row with it */
        if (P.n_rows >= ROWS)
            return;
        row = P.n_rows++;
    } else {
        for (int r = 0; r < P.n_rows; r++)
            if (P.l_dd[r] == PICKING)
                row = r;
        if (row < 0)
            return;
    }
    snprintf(P.lay[row], sizeof P.lay[0], "%s", PICK[k]);
    join();
    input_apply_layout(dpy(), &P.in);   /* you feel it while you try */
    show_rows();
    sx_window_relayout(form_window(P.form));
    form_changed(P.form);
}

/* one layout: an item, or (with variants) a flyout */
static void menu_layout(SxApp *a, SxMenu *m, const XkbLayout *l)
{
    XkbVariant v[XKB_MAX_VARIANTS];
    int nv = xkb_variants(l->name, v, XKB_MAX_VARIANTS);
    long as_is = pick_add(l->name);
    if (nv <= 1) {
        sx_menu_add(m, l->desc, on_pick, (void *) as_is);
        return;
    }
    SxMenu *sub = sx_menu_new(a);
    sx_menu_add(sub, l->desc, on_pick, (void *) as_is);
    sx_menu_add_separator(sub);
    for (int i = 1; i < nv; i++) {
        char code[96];
        snprintf(code, sizeof code, "%s(%s)", l->name, v[i].name);
        sx_menu_add(sub, v[i].desc, on_pick, (void *) pick_add(code));
    }
    sx_menu_add_sub(m, l->desc, sub);
}

static SxMenu *layout_menu(SxWidget *w, void *data)
{
    (void) data;
    PICKING = w;
    N_PICK = 0;
    SxApp *a = w->win->app;
    SxMenu *m = sx_menu_new(a);
    int i = 0, own = 0;
    for (; i < P.n_all && P.all[i].own; i++)
        if (!*P.all[i].variant) {       /* a part of your file: in its flyout */
            menu_layout(a, m, &P.all[i]);
            own = 1;
        }
    if (own && i < P.n_all)
        sx_menu_add_separator(m);
    for (; i < P.n_all; i++)
        if (!*P.all[i].variant)
            menu_layout(a, m, &P.all[i]);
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
    XTranslateCoordinates(a->dpy, w->win->win, a->root, w->x, w->y + w->h + sx_pt(a, 1.5), &rx, &ry, &child);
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

    form_until_logout(f);               /* all three tabs */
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
    form_text(f, N_("Empty"));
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
    static const char *const NL[] = { N_("Default"), N_("On"), N_("Off") };
    for (int k = 0; k < 3; k++)
        P.numlock[k] = sx_radio_new(win, _(NL[k]), 140, k == 0);
    form_line(f, N_("Num Lock at login"), P.numlock, 3);
    for (int k = 0; k < 3; k++)
        P.capslock[k] = sx_radio_new(win, _(NL[k]), 141, k == 0);
    form_line(f, N_("Caps Lock at login"), P.capslock, 3);
    form_row(f, NULL, sx_entry_new(win, "", _("try it here")));

    form_column(f, 0);
    form_tab(f, TAB_MOUSE);
    P.mspeed = sx_slider_new(win, -100, 100, 0, "");
    form_row(f, N_("Speed"), P.mspeed);
    form_text(f, N_("-100 slow, 0 default, 100 fast"));
    P.n_themes = sx_pointer_themes(P.themes, 64);
    P.theme_names[0] = N_("Default");
    for (int k = 0; k < P.n_themes; k++)
        P.theme_names[k + 1] = P.themes[k].name;
    P.ptr = sx_dropdown_new(win, P.theme_names, P.n_themes + 1, 0);
    form_row(f, N_("Pointer"), P.ptr);
    P.psize = sx_dropdown_new(win, SIZE_N, N_SIZES, 0);
    form_row(f, N_("Pointer size"), P.psize);
    form_text(f, N_("Running programs follow when they are started again"));

    form_tab(f, TAB_TOUCHPAD);
    if (P.in.has_touchpad) {
        P.tp_on = sx_check_new(win, _("On"), 1);
        P.tp_tap = sx_check_new(win, _("Tap to click"), 1);
        P.tp_nat = sx_check_new(win, _("Natural scrolling"), 0);
        P.tspeed = sx_slider_new(win, -100, 100, 0, "");
        form_row(f, NULL, P.tp_on);
        form_row(f, NULL, P.tp_tap);
        form_row(f, NULL, P.tp_nat);
        form_row(f, N_("Speed"), P.tspeed);
    } else {
        form_text(f, N_("No touchpad here."));
    }
    form_tab(f, 0);

    SxWidget *live[] = { P.delay, P.rate, P.mspeed, P.ptr, P.psize, P.tp_on, P.tp_tap, P.tp_nat, P.tspeed, P.numlock[0], P.numlock[1],
                         P.numlock[2], P.capslock[0], P.capslock[1], P.capslock[2] };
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
    if (reverting) {
        input_apply(dpy(), &P.in);
        input_apply_pointer(dpy(), &P.in);      /* also back to none */
    }
    show();
    form_show_tab(f, TAB);
}

static int apply(SysForm *f, char *msg, int len)
{
    (void) f;
    int ok = input_save(&P.in);
    if (ok)
        sx_settings_tell(sys_app(), "input");   /* the window manager's pointers, GTK's */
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
