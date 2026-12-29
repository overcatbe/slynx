/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxsys: the system app. One window for the whole machine: the desktop, the AI on it, what
 * runs, how safe it is, what it serves.
 *
 * The sidebar has the areas as headings and their pages below, with a search on top. The page
 * on the right is built when it is opened (and its widgets go when another page opens), scrolls
 * when it's long, and has Apply and Revert at the bottom when it has something to apply. What isn't
 * applied when you leave the page (or close the window) is dropped, and the status line says so.
 *
 *   slynxsys                 the window, first page
 *   slynxsys --page ai/chat     straight to a page; with a tab: --page desktop/programs/millersx.
 *                               Only one slynxsys: an open one shows the page and comes forward
 *   slynxsys --list          the pages' ids */
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include "aicheck.h"
#include "sys.h"
#include <X11/keysym.h>
#include "askpass.h"
#include "remote.h"
#include <strings.h>
#include "guard.h"
#include "tools.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    SxWindow *win;
    SxWidget *search, *sidebar, *title, *status, *revert, *apply;
    SxWidget *version;              /* "slynx 0.1.7" at the sidebar's foot (Documentation → About slynx: more) */
    SxScroll *scroll, *side_scroll, *col_scroll;
    SysForm *form;
    int page;
    SxWidget *group_tabs;           /* a group's tab bar, under the title */
    SxWidget *group_col;            /* a group that holds pages with tabs: its pages as a column */
    int book_col;                   /* the column is the Handbook's pages (Documentation, beside its tabs) */
    int tabs_level;                 /* which level the tab bar picks: 1 the group's, 2 a group in it */
    int last_tab[64], last_tab2[64];   /* each group's tab when it was left; its inner group's */
    Atom go;                        /* "open this page": sent to ourselves (sys_go) */
    SxWidget *alert;                /* a yellow line above the title: the slynx keyring isn't in use */
    SxWidget *stop_all;             /* AI: Stop all, at the right end of its tab row */
} Sys;

static Sys *SYS;

/* ---- the alert line: one yellow line over every page while the slynx keyring isn't in use (in a slynx
 * session: on another desktop its keyring is that desktop's business);
 * a click opens Security → Passwords & keyring. Not on that page itself (its own section says it) */
typedef struct {
    SxWidget base;
    char *text;
} Alert;

static void alert_paint(SxWidget *w, SxCanvas *c)
{
    Alert *al = (Alert *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    XftColor yellow, tint;
    sx_color_mix(a, &t->ok, &t->danger, 50, &yellow);
    sx_color_mix(a, &t->bg, &yellow, w->hover ? 34 : 22, &tint);
    int r = sx_pt(a, 3), pad = sx_space(a, SX_TO_LABEL);
    sx_rrect(c, &tint, w->x, w->y, w->w, w->h, r);
    sx_fill(c, &yellow, w->x, w->y + r, sx_pt(a, 2.25), w->h - 2 * r);
    char fit[512];
    sx_text_fit(a, a->font, al->text, w->w - 3 * pad, fit, sizeof fit);
    sx_text(c, a->font, &t->fg, w->x + 2 * pad, w->y + (w->h - sx_font_height(a->font)) / 2, fit);
}

static void alert_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = sx_text_width(a, a->font, ((Alert *) w)->text) + 3 * sx_space(a, SX_TO_LABEL);
    *height = sx_control_height(a);
}

static void alert_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y;
    if (inside)
        sys_go("security/keyring");
    (void) w;
}

static void alert_destroy(SxWidget *w)
{
    free(((Alert *) w)->text);
}

static const SxClass ALERT = { .name = "alert", .paint = alert_paint, .size = alert_size,
                               .release = alert_release, .destroy = alert_destroy };

static SxWidget *alert_new(SxWindow *win)
{
    Alert *al = calloc(1, sizeof *al);
    al->base.cls = &ALERT;
    al->text = strdup("");
    sx_window_add(win, &al->base);
    return &al->base;
}

static void alert_set(SxWidget *w, const char *text)
{
    Alert *al = (Alert *) w;
    free(al->text);
    al->text = strdup(text);
    sx_widget_redraw(w);
}

static int keyring_page_shown(void)
{
    return SYS && SYS->form && !strcmp(form_page(SYS->form)->id, "security/keyring");
}

/* the alert line and the sidebar's "!" as things are now (at the start, a page opened, a move) */
void sys_keyring_marks(void)
{
    if (!SYS || !SYS->alert)
        return;
#ifdef SLYNX_NO_KEYRING
    return;                             /* built without the keyring: nothing to switch on */
#endif
    if (!sx_in_slynx())
        return;
    int ours = sys_keyring_ours(), sec = -1;
    for (int i = 0; i < N_PAGES; i++)
        if (!strcmp(PAGES[i]->id, "security"))
            sec = i;
    if (sec >= 0)
        sx_sidebar_item_mark(SYS->sidebar, sec, !ours);
    if (!ours)
        alert_set(SYS->alert, sys_keyring_other()
                                  ? _("You're still using gnome-keyring. Change to the slynx keyring here →")
                              : sys_keyring_any()
                                  ? _("The slynx keyring isn't switched on. Switch it on here →")
                                  : _("No keyring: passwords aren't kept. Switch it on here →"));
    int show = !ours && !keyring_page_shown();
    if (SYS->alert->visible != show) {
        sx_widget_show(SYS->alert, show);
        sx_window_relayout(SYS->win);
    }
}
/* the tab a page was asked for ("desktop/programs/millersx": millerSX), "" none; the page
 * reads it while it's built (sys_page_tab); EMBEDDED: it is shown as a group's tab */
#define WANTED_MAX 1200         /* a folder's path can be in it (system/disks/…) */
static char TAB_WANTED[WANTED_MAX];
static int EMBEDDED;

/* the sidebar and a group's column: as wide as the longest name (or least), at most 176 pt */
static int names_width(SxWidget *names, int least)
{
    SxApp *a = names->win->app;
    int w, h, most = sx_pt(a, 176);
    sx_widget_size(names, &w, &h);
    w += sx_pt(a, 18);                  /* the › at the right end */
    w = w > least ? w : least;
    return w < most ? w : most;
}

static int side_width(Sys *s)
{
    SxApp *a = s->win->app;
    return names_width(s->sidebar, sx_text_width(a, a->font, _("Search settings…")) + sx_pt(a, 16.5) +
                                       2 * sx_space(a, SX_TO_LABEL) + 2 * sx_space(a, SX_TO_LABEL));
}

static int col_width(Sys *s)            /* the Handbook's names are long, they wrap: all of it */
{
    return s->book_col ? sx_pt(s->win->app, 176) : names_width(s->group_col, 0);
}

/* the strip at the bottom: status on the left, Revert and Apply on the right */
static int bar_height(SxApp *a)
{
    return sx_control_height(a) + 2 * sx_space(a, SX_TO_LABEL);
}

/* a page's icon (tools/icons/draw.py, NAV): slynxsys-<the last part of its id>; NULL for a page
 * without one of its own */
static const char *nav_icon(const char *id, char *out, size_t n)
{
    static const char *const HAVE[] = { "appearance", "programs", "system", "tools", "ai", "security", "server",
                                        "documentation", "input", "sound", "network", "power", "hardware", "disks", "sensors",
                                        "startup", "web", "wireguard", "remote" };
    const char *last = strrchr(id, '/') ? strrchr(id, '/') + 1 : id;
    if (!strcmp(last, "doc"))
        last = "documentation";
    for (size_t k = 0; k < sizeof HAVE / sizeof HAVE[0]; k++)
        if (!strcmp(HAVE[k], last)) {
            snprintf(out, n, "slynxsys-%s", last);
            return out;
        }
    return NULL;
}

/* the page's icon, big and faint behind it ("overlay in huge … in the background"):
 * bottom right of the page area, about 45 % of it; the page's own icon, else
 * its area's (SSH: Security's shield). 10 % strong, in the thin weight big icons have; all of it in
 * the window, a margin from the edges ("so that they don't run"). */
#define WATERMARK_PCT 10

static void watermark(SxWindow *w, SxCanvas *c, int left)
{
    static SxImage *im;
    static char have[64];
    static int have_size;
    if (!SYS)
        return;
    SxApp *a = w->app;
    char name[64];
    const char *id = SYS->form ? form_page(SYS->form)->id : PAGES[SYS->page]->id;
    /* a slynx program's own page (Programs → slynxterm …): its own icon ("those are nice") */
    const char *last = strrchr(id, '/') ? strrchr(id, '/') + 1 : id;
    if (!strncmp(last, "slynx", 5))
        snprintf(name, sizeof name, "%s", last);
    else if (!strcmp(last, "terminal"))
        snprintf(name, sizeof name, "slynxterm");
    else if (!nav_icon(id, name, sizeof name) && !nav_icon(PAGES[SYS->page]->id, name, sizeof name))
        return;
    int area_w = w->w - left, area_h = w->h - bar_height(a);
    int size = (area_w < area_h ? area_w : area_h) * 45 / 100;
    if (size < sx_pt(a, 48))
        return;
    if (!im || strcmp(have, name) || have_size != size) {      /* a new page or a new size: drawn anew */
        sx_image_free(im);
        im = sx_icon_load_ours(a, name, size);
        snprintf(have, sizeof have, "%s", name);
        have_size = size;
    }
    if (!im)
        return;
    sx_canvas_clip(c, left, 0, area_w, area_h);
    int margin = 3 * sx_space(a, SX_TO_LABEL);
    sx_image_draw_faded(c, im, w->w - size - margin, area_h - size - margin, size, size, WATERMARK_PCT);
    sx_canvas_unclip(c);
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    SxApp *a = w->app;
    SxTheme *t = &a->theme;
    int side = side_width(data);
    sx_fill(c, &t->sidebar, 0, 0, side, w->h);
    sx_fill(c, &t->border, side, 0, 1, w->h);
    int left = side + 1;
    if (SYS && SYS->group_col) {        /* the group's column: like the sidebar, a line after it */
        int col = col_width(SYS);
        sx_fill(c, &t->sidebar, left, 0, col, w->h);
        sx_fill(c, &t->border, left + col, 0, 1, w->h);
        left += col + 1;
    }
    sx_fill(c, &t->border, left, w->h - bar_height(a), w->w - left, 1);
    watermark(w, c, left);
}

static void layout(SxWindow *w, void *data)
{
    Sys *s = data;
    SxApp *a = w->app;
    int pad = sx_space(a, SX_TO_LABEL), ch = sx_control_height(a), side = side_width(s);
    int bar = bar_height(a), bw, bh;

    sx_widget_place(s->search, pad, pad, side - 2 * pad, ch);
    /* the sidebar scrolls on its own when the window is lower than all its pages */
    int sy = ch + 2 * pad, vw, vh;
    sx_widget_size(s->version, &vw, &vh);       /* the version at the sidebar's foot */
    sx_widget_place(s->version, pad, w->h - vh - pad, side - 2 * pad, vh);
    sx_scroll_area(s->side_scroll, 0, sy, side, w->h - sy - vh - 2 * pad);
    sx_widget_size(s->sidebar, &bw, &bh);
    sx_scroll_place(s->side_scroll, s->sidebar, 0, 0, side, bh);
    sx_scroll_content(s->side_scroll, bh + pad);

    int col = 0;                    /* a group's column of pages, between the sidebar and the page */
    if (s->group_col) {
        int cw = col_width(s);
        col = cw + 1;
        if (s->book_col)
            sx_sidebar_wrap(s->group_col, cw);
        sx_widget_size(s->group_col, &bw, &bh);
        if (s->book_col) {          /* a long one: it scrolls on its own */
            sx_scroll_area(s->col_scroll, side + 1, pad, cw, w->h - pad);
            sx_scroll_place(s->col_scroll, s->group_col, side + 1, 0, cw, bh);
            sx_scroll_content(s->col_scroll, bh + pad);
        } else {
            sx_widget_place(s->group_col, side + 1, ch + 2 * pad, cw, bh);
        }
    }
    if (!s->book_col) {
        sx_scroll_area(s->col_scroll, 0, 0, 0, 0);
        sx_scroll_content(s->col_scroll, 0);
    }
    int x = side + 1 + col + sx_space(a, SX_EDGE), right = w->w - sx_space(a, SX_EDGE);
    SxWidget *header = s->form ? form_get_header(s->form) : NULL;
    int top;                        /* tabs and page: the whole width of the window */
    int ty = 2 * pad;
    if (s->alert && s->alert->visible) {    /* the keyring's alert line, above the title */
        sx_widget_place(s->alert, x, ty, right - x, ch);
        ty += ch + 2 * pad;
    }
    sx_widget_size(s->title, &bw, &bh);
    sx_widget_place(s->title, x, ty, right - x, bh);
    top = ty + pad + bh;
    int sw = 0;                     /* AI: Stop all at the right end of the tab row (or the title's) */
    if (s->stop_all->visible) {
        int sh, th = bh;
        sx_widget_size(s->stop_all, &sw, &sh);
        if (s->group_tabs) {
            int tw;
            sx_widget_size(s->group_tabs, &tw, &th);
            sx_widget_place(s->stop_all, right - sw, top + (th - ch) / 2, sw, ch);
        } else {
            sx_widget_place(s->stop_all, right - sw, ty + (th - ch) / 2, sw, ch);
            sx_widget_place(s->title, x, ty, right - x - sw - 2 * pad, th);
        }
    }
    if (s->group_tabs) {            /* a group: its tabs under the title, the page's own under them */
        sx_widget_size(s->group_tabs, &bw, &bh);
        int hw = right - x - (sw ? sw + 2 * pad : 0);
        sx_widget_place(s->group_tabs, x, top, hw, bh);
        top += bh + pad;
    }
    if (header) {                   /* the page's tabs stay under its title; what's below them scrolls */
        sx_widget_size(header, &bw, &bh);
        int hw = right - x;
        sx_widget_place(header, x, top, hw, bh);
        top += bh + pad;
    }

    /* the page: as wide as the window */
    int region_x = side + 1 + col, region_w = w->w - region_x;
    sx_scroll_area(s->scroll, region_x, top, region_w, w->h - bar - top);
    int width = right - x;
    if (PAGES[s->page]->side_column && !(s->form && form_page(s->form)->wide))   /* Security, Server: the page in the
                                                                             * left 2/3, the right 1/3 free */
        width = (width - sx_space(a, SX_COLUMNS)) * 2 / 3;
    if (s->form) {
        form_view_height(s->form, w->h - bar - top);
        form_layout(s->form, x, width);
    }

    int by = w->h - bar + pad;
    sx_widget_size(s->apply, &bw, &bh);
    int ax = w->w - sx_space(a, SX_EDGE) - bw;
    sx_widget_place(s->apply, ax, by, bw, ch);
    int aw = bw;
    sx_widget_size(s->revert, &bw, &bh);
    sx_widget_place(s->revert, ax - pad - bw, by, bw, ch);
    (void) aw;
    sx_widget_place(s->status, x, by, ax - pad - bw - pad - x, ch);
}

/* Apply and Revert only count when there is something to apply and something changed */
static void buttons(void *data)
{
    Sys *s = data;
    const SysPage *p = s->form ? form_page(s->form) : PAGES[s->page];   /* the page shown (in a group: its tab) */
    int has = p->apply != NULL && (!s->form || form_apply_shown(s->form)), dirty = s->form && form_dirty(s->form);
    sx_widget_show(s->apply, has);
    sx_widget_show(s->revert, has);
    sx_widget_disable(s->apply, !dirty || (s->form && form_apply_held(s->form)));
    sx_widget_disable(s->revert, !dirty);
}

static void on_group_tab(SxWidget *w, void *data);
static void on_group_col(SxWidget *w, void *data);
static void on_book_col(SxWidget *w, void *data);
static const char *small(const char *s);

/* a group's tab by what was asked for (its label or its part's name), else dflt */
static int pick_tab(const SysPage *g, const char *want, int dflt)
{
    for (int t = 0; want && *want && t < g->n_tabs; t++)
        if (!strcasecmp(want, g->tabs[t].label) || (g->tabs[t].sub && !strcasecmp(want, g->tabs[t].sub)))
            return t;
    return dflt >= 0 && dflt < g->n_tabs ? dflt : 0;
}

/* a group holding a page with tabs of its own (or a group): its pages as a column, so there is
 * never more than one row of tabs */
static int uses_column(const SysPage *g)
{
    for (int t = 0; t < g->n_tabs; t++)
        if (!g->tabs[t].sub && (g->tabs[t].page->own_tabs || g->tabs[t].page->n_tabs))
            return 1;
    return 0;
}

static SxWidget *tab_bar(Sys *s, const SysPage *g, int k)
{
    static const char *labels[16];
    for (int t = 0; t < g->n_tabs && t < 16; t++)
        labels[t] = _(g->tabs[t].label);   /* names translated where shown (pages: N_) */
    SxWidget *b = sx_tabs_new(s->win, labels, g->n_tabs, k);
    sx_tabs_brand(b, 1);                /* slynxnav, slynxterm …: their own part in the accent */
    sx_widget_on_change(b, on_group_tab, s);
    return b;
}


/* Documentation: the Handbook's pages as a column, the one shown marked and in sight */
static void book_column(Sys *s, const char *page)
{
    int is_new = !s->group_col;
    if (is_new) {
        s->group_col = sx_sidebar_new(s->win);
        sx_sidebar_brand(s->group_col, 1);
        sx_widget_on_change(s->group_col, on_book_col, s);
        s->book_col = 1;
        sx_sidebar_wrap(s->group_col, col_width(s));
    }
    int k = sys_handbook_column(s->group_col, page), h = 0;
    sx_sidebar_set(s->group_col, k);    /* -1, the first page: a heading, so none */
    int y = sx_sidebar_item_y(s->group_col, k, &h), room = s->win->h - 3 * sx_space(s->win->app, SX_TO_LABEL);
    if (is_new)
        sx_scroll_to(s->col_scroll, 0);
    if (y >= 0 && (y < s->col_scroll->offset || y + h > s->col_scroll->offset + room)) {
        int bw, bh;
        sx_widget_size(s->group_col, &bw, &bh);
        sx_scroll_content(s->col_scroll, bh);
        sx_scroll_to(s->col_scroll, y - room / 3);
    }
}

static void open_page(Sys *s, int i)
{
    /* the column and the tabs are made anew: the keyboard goes from the old ones to the new */
    int in_col = s->group_col && s->win->focus == s->group_col, in_tabs = s->group_tabs && s->win->focus == s->group_tabs;
    if (s->form)
        form_free(s->form);
    s->form = NULL;
    if (s->group_tabs) {
        sx_widget_destroy(s->group_tabs);
        s->group_tabs = NULL;
    }
    int book = !strcmp(PAGES[i]->id, "doc");
    if (s->group_col && !(book && s->book_col)) {   /* the Handbook's stays from page to page: its place, the keyboard */
        sx_widget_destroy(s->group_col);
        s->group_col = NULL;
        s->book_col = 0;
    }
    s->page = i;
    const SysPage *g = PAGES[i], *p = g;
    const char *sub = NULL, *title = g->name;
    char w1[WANTED_MAX] = "", *w2 = NULL;  /* what was asked for: "Startup/services" */
    snprintf(w1, sizeof w1, "%s", TAB_WANTED);
    if ((w2 = strchr(w1, '/')))
        *w2++ = 0;
    if (g->n_tabs) {
        int k = pick_tab(g, w1, i < 64 ? s->last_tab[i] : 0);
        if (i < 64)
            s->last_tab[i] = k;
        if (uses_column(g)) {
            s->group_col = sx_sidebar_new(s->win);
            for (int t = 0; t < g->n_tabs; t++)
                sx_sidebar_item(s->group_col, _(g->tabs[t].label), t);   /* as named: millerSX, slynxbar */
            sx_sidebar_brand(s->group_col, 1);
            sx_sidebar_set(s->group_col, k);
            sx_widget_on_change(s->group_col, on_group_col, s);
            title = g->tabs[k].label;
        } else {
            s->group_tabs = tab_bar(s, g, k);
            s->tabs_level = 1;
        }
        p = g->tabs[k].page;
        sub = g->tabs[k].sub;
        if (p->n_tabs) {                /* a group in the group (System → Startup): its tabs */
            int k2 = pick_tab(p, w2, i < 64 ? s->last_tab2[i] : 0);
            if (i < 64)
                s->last_tab2[i] = k2;
            s->group_tabs = tab_bar(s, p, k2);
            s->tabs_level = 2;
            sub = p->tabs[k2].sub;
            p = p->tabs[k2].page;
        }
    }
    /* what the page itself is asked to show: its part (sub), or one of its own tabs, the name left
     * over after the group's ("system/network/Bluetooth"; a docs link) */
    const char *own = g->n_tabs ? (w2 ? w2 : "") : w1;
    snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s", sub ? sub : own);
    EMBEDDED = sub != NULL;
    if (book)
        book_column(s, strcmp(p->id, "doc/handbook") ? "" : TAB_WANTED);
    s->form = form_new(s->win, s->scroll, p);
    form_on_change(s->form, buttons, s);
    if (p->build)
        p->build(s->form);
    if (p->load)
        p->load(s->form);
    TAB_WANTED[0] = 0;
    sx_label_set(s->title, _(title));    /* a group with a column: the page picked in it */
    sx_widget_show(s->stop_all, !strcmp(g->id, "ai"));
    sx_sidebar_set(s->sidebar, i);
    buttons(s);
    sys_keyring_marks();                /* the alert line: on every page but the keyring's own */
    sx_scroll_to(s->scroll, 0);
    sx_window_relayout(s->win);
    if (in_col && s->group_col)
        sx_window_focus(s->win, s->group_col);
    else if (in_tabs && s->group_tabs)
        sx_window_focus(s->win, s->group_tabs);
}

/* → from the sidebar into the column beside it, ← back */
static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) data;
    if (!SYS || !SYS->group_col || (state & (ControlMask | Mod1Mask | ShiftMask)))
        return 0;
    if (ks == XK_Right && w->focus == SYS->sidebar)
        sx_window_focus(w, SYS->group_col);
    else if (ks == XK_Left && w->focus == SYS->group_col)
        sx_window_focus(w, SYS->sidebar);
    else
        return 0;
    return 1;
}

/* Leaving a page with changes not applied: they're dropped, as Revert would (what the files say,
 * and set again where the page had tried them out live), and the status line says so. Not saved
 * means not kept: no wall of "Apply or Revert first". */
static void drop_changes(Sys *s)
{
    if (!s->form || !form_dirty(s->form)) {
        sx_label_set(s->status, "");    /* you went elsewhere: the last page's news are old */
        return;
    }
    const SysPage *p = form_page(s->form);
    if (p->load)
        p->load(s->form);
    form_clean(s->form);
    char msg[256];
    snprintf(msg, sizeof msg, _("%s: changes not kept."), _(p->name));
    sx_label_set(s->status, msg);
}

/* another tab or another page in the column: like another page */
static int may_leave(Sys *s)
{
    drop_changes(s);
    return 1;
}

static void on_group_tab(SxWidget *w, void *data)
{
    Sys *s = data;
    int k = sx_tabs_get(w), i = s->page;
    const SysPage *g = PAGES[i];
    if (s->tabs_level == 2) {           /* the inner group's tabs (System → Startup) */
        int k1 = i < 64 ? s->last_tab[i] : 0;
        const SysPage *inner = g->tabs[k1].page;
        if (k < 0 || k >= inner->n_tabs || (i < 64 && k == s->last_tab2[i]))
            return;
        if (!may_leave(s)) {
            sx_tabs_set(w, i < 64 ? s->last_tab2[i] : 0);
            return;
        }
        snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s/%s", g->tabs[k1].label, inner->tabs[k].label);
    } else {
        if (k < 0 || k >= g->n_tabs || (i < 64 && k == s->last_tab[i]))
            return;
        if (!may_leave(s)) {
            sx_tabs_set(w, i < 64 ? s->last_tab[i] : 0);
            return;
        }
        snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s", g->tabs[k].label);
    }
    open_page(s, i);
}

static void on_book_col(SxWidget *w, void *data)
{
    (void) data;
    const char *id = sys_handbook_id(sx_sidebar_get(w));
    char to[80];
    snprintf(to, sizeof to, "doc/handbook/%s", id);
    if (*id)
        sys_go(to);
}

static void on_group_col(SxWidget *w, void *data)
{
    Sys *s = data;
    int k = sx_sidebar_get(w), i = s->page;
    const SysPage *g = PAGES[i];
    if (k < 0 || k >= g->n_tabs || (i < 64 && k == s->last_tab[i]))
        return;
    if (!may_leave(s)) {
        sx_sidebar_set(w, i < 64 ? s->last_tab[i] : 0);
        return;
    }
    snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s", g->tabs[k].label);
    open_page(s, i);
}

static void on_page(SxWidget *w, void *data)
{
    Sys *s = data;
    int i = sx_sidebar_get(w);
    if (i < 0 || i == s->page)
        return;
    drop_changes(s);
    open_page(s, i);
}

static void on_apply(SxWidget *w, void *data)
{
    (void) w;
    Sys *s = data;
    const SysPage *p = s->form ? form_page(s->form) : PAGES[s->page];   /* the page shown, not its group */
    char msg[256] = "Applied.";
    if (p->apply && p->apply(s->form, msg, sizeof msg))
        form_clean(s->form);
    sx_label_set(s->status, msg);
}

/* AI → Stop all: the model and the helpers marked for it; the page shown again a moment later,
 * when they've gone (unless it has changes not applied) */
static SysForm *STOPPED_ON;

static void stop_all_shown(SxApp *app, void *data)
{
    (void) app;
    Sys *s = data;
    if (s->form && s->form == STOPPED_ON && !form_dirty(s->form)) {
        const SysPage *p = form_page(s->form);
        if (p->load)
            p->load(s->form);
        sx_window_relayout(s->win);
    }
    STOPPED_ON = NULL;
}

static void on_stop_all(SxWidget *w, void *data)
{
    (void) w;
    Sys *s = data;
    char msg[700];
    tools_stop_all(msg, sizeof msg);
    sx_label_set(s->status, msg);
    STOPPED_ON = s->form;
    sx_after(s->win->app, 1500, stop_all_shown, s);
}

static void on_revert(SxWidget *w, void *data)
{
    (void) w;
    Sys *s = data;
    const SysPage *p = s->form ? form_page(s->form) : PAGES[s->page];   /* the page shown, not its group */
    if (p->load)
        p->load(s->form);
    form_clean(s->form);
    sx_label_set(s->status, _("Back to what the files say."));
}

/* the search: a page stays in the sidebar if its name, area or words have every typed word */
static void on_search(SxWidget *w, void *data)
{
    Sys *s = data;
    const char *q = sx_entry_get(w);
    for (int i = 0; i < N_PAGES; i++) {
        const SysPage *p = PAGES[i];
        int match = 1;
        char word[64];
        const char *c = q;
        while (*c && match) {
            while (*c == ' ')
                c++;
            int n = 0;
            while (*c && *c != ' ' && n < (int) sizeof word - 1)
                word[n++] = *c++;
            word[n] = 0;
            int found = !n || sx_fold_contains(p->name, word) || sx_fold_contains(p->area, word) || (p->words && sx_fold_contains(p->words, word)) ||
                        sx_fold_contains(_(p->name), word) || sx_fold_contains(_(p->area), word);   /* in your language too */
            for (int t = 0; !found && t < p->n_tabs; t++) {  /* a group: what its tabs are about */
                const SysPage *q = p->tabs[t].page;
                found = sx_fold_contains(p->tabs[t].label, word) || sx_fold_contains(q->name, word) || (q->words && sx_fold_contains(q->words, word));
            }
            if (!found)
                match = 0;
        }
        sx_sidebar_show_item(s->sidebar, i, match);
    }
    sx_window_relayout(s->win);
}

static int page_by_id(const char *id)
{
    for (int i = 0; i < N_PAGES; i++)
        if (!strcmp(PAGES[i]->id, id))
            return i;
    return -1;
}


const char *sys_page_tab(void)
{
    return TAB_WANTED;
}

/* a page with tabs of its own: which one it was asked for (by its name, any case), else dflt */
int sys_page_tab_index(const char *const *names, int n, int dflt)
{
    size_t wl = strlen(TAB_WANTED);
    for (int i = 0; i < n && TAB_WANTED[0]; i++)    /* the name, or its first word(s): "Language" */
        if (!strcasecmp(names[i], TAB_WANTED) || (!strncasecmp(names[i], TAB_WANTED, wl) && names[i][wl] == ' '))
            return i;
    return dflt;
}

/* a page by its id, or by its id and a tab after one more / */
int sys_embedded(void)
{
    return EMBEDDED;
}

/* a page by an address: its own id; a group's page by that page's id (the group, on its tab; in a
 * group in a group: "Startup/services"); and one part more after a / for a tab ("…/millersx") */
static int page_and_tab(const char *arg)
{
    TAB_WANTED[0] = 0;
    if (!strcmp(arg, "ai/models"))     /* AI → Models is Chat now */
        arg = "ai/chat";
    char book[120];
    if (!strncmp(arg, "doc/", 4) && sys_handbook_has(arg + 4) && strcmp(arg, "doc/icons")) {    /* a Handbook page by its name */
        snprintf(book, sizeof book, "doc/handbook/%s", arg + 4);
        arg = book;
    } else if (!strcmp(arg, "doc/programs")) {
        arg = "doc/handbook";
    }
    int i = page_by_id(arg);
    if (i >= 0)
        return i;
    for (int g = 0; g < N_PAGES; g++)
        for (int t = 0; t < PAGES[g]->n_tabs; t++) {
            const SysPage *p = PAGES[g]->tabs[t].page;
            if (!strcmp(p->id, arg)) {          /* the first tab showing it */
                snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s", PAGES[g]->tabs[t].label);
                return g;
            }
            for (int u = 0; u < p->n_tabs; u++)  /* a group in the group */
                if (!strcmp(p->tabs[u].page->id, arg)) {
                    snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s/%s", PAGES[g]->tabs[t].label, p->tabs[u].label);
                    return g;
                }
        }
    char id[WANTED_MAX];
    if (!sx_fits(id, "%s", arg))
        return -1;
    char *slash = strrchr(id, '/');
    if (!slash)
        return -1;
    *slash = 0;
    i = page_and_tab(id);
    if (i >= 0) {                       /* the last part: one tab further down */
        char more[WANTED_MAX];
        if (sx_fits(more, "%s%s%s", TAB_WANTED, *TAB_WANTED ? "/" : "", slash + 1))   /* else: the tab as it was */
            snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s", more);
    }
    return i;
}

/* how the sidebar and a group's column write a name (capitals back): its first
 * letter a capital, but slynx's own programs stay small (slynxnav, slynxsys) */
static const char *small(const char *s)
{
    static char out[128];
    snprintf(out, sizeof out, "%s", s);
    if (!strncasecmp(out, "slynx", 5)) {
        for (char *p = out; *p; p++)
            *p = (char) tolower((unsigned char) *p);
    } else {
        out[0] = (char) toupper((unsigned char) out[0]);
    }
    return out;
}

/* ---- for pages ---- */
static SxApp *ALONE;                    /* a small window without slynxsys around it (--icon) */
SxApp *sys_app(void)
{
    return SYS ? SYS->win->app : ALONE;
}

/* a program started on its own (a terminal, a browser): detached, it outlives slynxsys */
/* a folder in your default program for folders (slynxsys → Programs → Defaults), else millerSX */
void sys_open_folder(const char *folder)
{
    char dir[1100];
    const char *home = getenv("HOME");
    if (folder[0] == '~' && (folder[1] == '/' || !folder[1]))
        snprintf(dir, sizeof dir, "%s%s", home ? home : "", folder + 1);
    else
        snprintf(dir, sizeof dir, "%s", *folder ? folder : (home ? home : "/"));
    char id[256] = "";
    sx_default_program("inode/directory", id, sizeof id);
    if (*id) {
        int n = 0;
        SxProgram **all = sx_programs_load(&n);
        for (int i = 0; i < n; i++)
            if (!strcmp(all[i]->id, id)) {
                sx_program_run(all[i], dir);
                sx_programs_free(all, n);
                return;
            }
        sx_programs_free(all, n);
    }
    char *argv[] = { "millersx", dir, NULL };
    sys_spawn(argv);
}

void sys_spawn(char *const argv[])
{
    sx_spawn(argv, NULL);               /* libslynx: the same as every slynx program starts things */
}

/* the page on screen now (a background job that ends late checks it's still its own) */
SysForm *sys_form(void)
{
    return SYS ? SYS->form : NULL;
}

/* f is still on screen, and is the same page (not a new one that got its memory) */
int sys_form_is(SysForm *f, unsigned token)
{
    return f && sys_form() == f && form_token(f) == token;
}

void sys_status(const char *text)
{
    if (SYS)
        sx_label_set(SYS->status, text);
}

/* slynxsys again, on this page (a language just saved: the window can only speak it from a fresh
 * start); said: what the new one says first (SLYNXSYS_SAID, read in main) */
void sys_restart(const char *page, const char *said)
{
    if (said)
        setenv("SLYNXSYS_SAID", said, 1);
    char *argv[] = { "slynxsys", "--page", (char *) page, NULL };
    execv("/proc/self/exe", argv);
    execvp("slynxsys", argv);
    unsetenv("SLYNXSYS_SAID");          /* neither worked: this one goes on */
}

/* ---- root jobs: slynx-roothelper through pkexec, for every page (one place) ---- */
pid_t sys_root(const char *const args[], const char *input, SxRunDone done, void *data)
{
    const char *argv[64] = { "pkexec", LIBEXECDIR "/slynx-roothelper" };     /* User: up to 41 */
    int n = 2;
    for (int i = 0; args[i] && n < 63; i++)
        argv[n++] = args[i];
    argv[n] = NULL;
    return sx_run_async(sys_app(), (char *const *) argv, input, NULL, SX_RUN_STDERR, done, data);
}

void sys_root_said(int code, const char *out, const char *ok, const char *failed, char *msg, size_t n)
{
    /* its last line that says something */
    const char *end = out + strlen(out);
    while (end > out && (end[-1] == '\n' || end[-1] == ' '))
        end--;
    const char *last = end;
    while (last > out && last[-1] != '\n')
        last--;
    int k = (int) (end - last) > 300 ? 300 : (int) (end - last);
    if (code == 0)
        snprintf(msg, n, "%s%s%.*s", ok, k ? ": " : ".", k, last);
    else if (code == 126 || code == 127)
        snprintf(msg, n, _("%s: no permission (the password window was closed, or pkexec is missing)."), failed);
    else
        snprintf(msg, n, "%s (%d)%s%.*s", failed, code, k ? ": " : ".", k, last);
}

/* Another page, from a page's own button: not now (that page's widgets are busy with this very
 * click), but as the next thing: a message to our own window. */
void sys_go(const char *id)
{
    int i = page_and_tab(id);
    if (!SYS || i < 0)
        return;
    Atom tab = TAB_WANTED[0] ? XInternAtom(SYS->win->app->dpy, TAB_WANTED, False) : 0;
    XEvent ev = { .xclient = { .type = ClientMessage, .window = SYS->win->win, .message_type = SYS->go,
                               .format = 32, .data.l = { i, (long) tab } } };
    XSendEvent(SYS->win->app->dpy, SYS->win->win, False, NoEventMask, &ev);
    XFlush(SYS->win->app->dpy);
}

/* the page shown, built again where it is (the screens changed): nothing raised, no other page */
void sys_again(void)
{
    if (SYS && SYS->page >= 0)
        open_page(SYS, SYS->page);
}

static void on_xevent(SxWindow *w, XEvent *ev, void *data)
{
    (void) w;
    Sys *s = data;
    if (ev->type == FocusIn && ev->xfocus.detail != NotifyInferior && s->form) {
        const SysPage *p = form_page(s->form);
        if (p->focus)
            p->focus(s->form);
        return;
    }
    if (ev->type == ClientMessage && ev->xclient.message_type == s->go) {
        int i = (int) ev->xclient.data.l[0];
        Atom tab = (Atom) ev->xclient.data.l[1];   /* from another slynxsys --page …/tab: its name */
        TAB_WANTED[0] = 0;
        if (tab) {
            char *n = XGetAtomName(s->win->app->dpy, tab);
            if (n) {
                snprintf(TAB_WANTED, sizeof TAB_WANTED, "%s", n);
                XFree(n);
            }
        }
        if (i >= 0 && i < N_PAGES) {
            if (i != s->page)
                drop_changes(s);
            open_page(s, i);
        }
        XMapRaised(s->win->app->dpy, s->win->win);
    }
}

/* the window closed: what wasn't applied is dropped first (a mouse speed tried out goes back) */
static void on_close(SxWindow *w, void *data)
{
    (void) data;
    if (SYS)
        drop_changes(SYS);
    sx_window_close(w);
}

/* ---- the session, at login: put what was kept to use, no window ---- */
#include "input.h"
#include "../bridges/bridges.h"
#include <X11/XKBlib.h>

static int apply_saved(void)
{
    SxApp *app = sx_open();             /* the theme, for the bridges */
    if (!app)
        return 1;
    Display *d = app->dpy;
    int maj = XkbMajorVersion, min = XkbMinorVersion;
    XkbUseExtension(d, &maj, &min);     /* the keyboard settings go through XKB */
    Input in;
    input_read(d, &in);
    if (input_load(&in)) {
        input_apply(d, &in);            /* keyboard, mouse, touchpad (Desktop → Input) */
        sx_settings_tell(app, "input"); /* the window manager's pointers */
    }
    input_apply_numlock(d, &in);        /* Num Lock and Caps Lock at login: on, off, or as they come */
    bridge_fontconfig();                /* how text is drawn, for every program */
    bridge_xft();
    /* the screens as they were kept (Desktop → Appearance → Screen): the one xrandr line */
    char path[1100], line[1200];
    sx_config_path("slynx/screen", path, sizeof path);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "xrandr ", 7))
            continue;
        int safe = 1;                   /* only what screen.c writes: names, numbers, -- options */
        for (char *p = line; *p; p++)
            if (!isalnum((unsigned char) *p) && !strchr(" -_.", *p))
                safe = 0;
        if (safe && system(line)) {
        }
    }
    if (f)
        fclose(f);
    sx_close(app);
    return 0;
}

/* --new-device …: a keyboard, mouse or touchpad plugged in (slynx-wm calls it) */
static int new_device(int argc, char **argv)
{
    SxApp *app = sx_open();
    if (!app)
        return 1;
    int maj = XkbMajorVersion, min = XkbMinorVersion;
    XkbUseExtension(app->dpy, &maj, &min);
    input_new_device(app->dpy, argc, argv);
    sx_close(app);
    return 0;
}

/* --icon CLASS [NAME [ID]]: the icons, to choose one for that program (a window's "Change icon…"); ID: its
 * desktop file, if there is one */
static int icon_main(const char *cls, const char *name, const char *id)
{
    void icon_window(const char *cls, const char *name, const char *id);
    ALONE = sx_open();
    if (!ALONE)
        return 1;
    icon_window(cls, name, id);
    sx_main(ALONE);
    sx_close(ALONE);
    return 0;
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxsys"))
        return 0;
    int start = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--version")) {      /* which slynx: for a bug report */
            char v[512];
            sx_version_text(v, sizeof v);
            fputs(v, stdout);
            return 0;
        }
        if (!strcmp(argv[i], "--apply"))
            return apply_saved();
        if (!strcmp(argv[i], "--new-device"))
            return new_device(argc - i - 1, argv + i + 1);
        if (!strcmp(argv[i], "--locale-env")) {     /* at login: the locale's formats, the language */
            extern int languages_env(void);
            return languages_env();
        }
        if (!strcmp(argv[i], "--guard")) {          /* at login: new D-Bus services blocked */
            int fresh = guard_login();
            if (fresh)
                printf("%d\n", fresh);
            return 0;
        }
        if (!strcmp(argv[i], "--leave")) {          /* at logout: other desktops get their look back */
            bridge_leave();
            return 0;
        }
        if (!strcmp(argv[i], "--list")) {
            for (int p = 0; p < N_PAGES; p++) {
                printf("%-22s %s / %s\n", PAGES[p]->id, PAGES[p]->area, PAGES[p]->name);
                for (int t = 0; t < PAGES[p]->n_tabs; t++) {
                    char id[200];
                    if (PAGES[p]->tabs[t].sub)  /* a part of a page: the group's address and the part */
                        snprintf(id, sizeof id, "%s/%s", PAGES[p]->id, PAGES[p]->tabs[t].sub);
                    else                        /* a page of its own: its own address */
                        snprintf(id, sizeof id, "%s", PAGES[p]->tabs[t].page->id);
                    printf("  %-20s   tab %s\n", id, PAGES[p]->tabs[t].label);
                }
            }
            return 0;
        }
        if (!strcmp(argv[i], "--icon") && i + 1 < argc)
            return icon_main(argv[i + 1], i + 2 < argc ? argv[i + 2] : argv[i + 1], i + 3 < argc ? argv[i + 3] : "");
        if (!strcmp(argv[i], "--askpass"))      /* ssh's password question (AI → Machines, askpass.c) */
            return askpass_main(argc - i + 1, argv + i - 1);
        if (!strcmp(argv[i], "--ai") && i + 1 < argc) {     /* another machine asks (over ssh) */
            const char *what = argv[i + 1];
            char msg[600] = "";
            if (!strcmp(what, "info")) {
                char *json = remote_info_json();
                printf("%s\n", json ? json : "{}");
                free(json);
                return 0;
            }
            int keep = i + 2 < argc && !strcmp(argv[i + 2], "--keep"), at = i + 2 + keep;
            if (at < argc && !strcmp(what, "start")) {
                int ok = remote_local_start(argv[at], !keep, msg, sizeof msg);
                printf("%s\n", msg);
                return ok > 0 ? 0 : ok < 0 ? 75 : 1;        /* 75: busy with another one, ask again later */
            }
            if (at < argc && !strcmp(what, "stop")) {
                int ok = remote_local_stop(argv[at], msg, sizeof msg);
                printf("%s\n", msg);
                return ok > 0 ? 0 : ok < 0 ? 75 : 1;
            }
            if (at < argc && !strcmp(what, "used"))
                return remote_local_used(argv[at]) ? 0 : 1;
            if (!strcmp(what, "check"))         /* the AI check, here (aicheck.c) */
                return aicheck_main(argc - i - 2, argv + i + 2);
            fprintf(stderr, "usage: slynxsys --ai info | start [--keep] ID | used ID | stop ID | check [--models | --all] [ID …]\n");
            return 1;
        }
        if (!strcmp(argv[i], "--page") && i + 1 < argc) {
            start = page_and_tab(argv[++i]);
            if (start < 0) {
                fprintf(stderr, "slynxsys: no page %s (slynxsys --list shows them)\n", argv[i]);
                return 1;
            }
            continue;
        }
        fprintf(stderr, "usage: slynxsys [--page AREA/PAGE | --icon CLASS [NAME [ID]] | --list | --apply | --leave | --guard]\n");
        return 1;
    }

    SxApp *app = sx_open();
    if (!app)
        return 1;
    /* one slynxsys: if one is open, it shows the page (and tab) asked for, comes to the front, and
     * this one ends */
    Atom running = XInternAtom(app->dpy, "SLYNXSYS_RUNNING", False);
    Window other = XGetSelectionOwner(app->dpy, running);
    if (other != None) {
        XEvent ev = { .xclient = { .type = ClientMessage, .window = other,
                                   .message_type = XInternAtom(app->dpy, "SLYNXSYS_GO", False), .format = 32,
                                   .data.l = { start, TAB_WANTED[0] ? (long) XInternAtom(app->dpy, TAB_WANTED, False) : 0 } } };
        XSendEvent(app->dpy, other, False, NoEventMask, &ev);
        XEvent act = { .xclient = { .type = ClientMessage, .window = other,
                                    .message_type = XInternAtom(app->dpy, "_NET_ACTIVE_WINDOW", False),
                                    .format = 32, .data.l = { 2, CurrentTime, 0 } } };
        XSendEvent(app->dpy, app->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &act);
        XSync(app->dpy, False);
        sx_close(app);
        return 0;
    }
    static Sys s;
    s.page = -1;
    double ww, wh;                             /* the WM puts it in the middle */
    sx_big_window(app, &ww, &wh);
    s.win = sx_window_new(app, "slynxsys", ww, wh, 675, 390, paint, NULL, &s);   /* layout: once the widgets are there */
    s.search = sx_entry_new(s.win, "", _("Search settings…"));
    sx_entry_search(s.search, 1);
    sx_window_main(s.win);
    sx_entry_live(s.search, 1);
    sx_widget_on_change(s.search, on_search, &s);
    s.sidebar = sx_sidebar_new(s.win);
    const char *area = "";
    for (int i = 0; i < N_PAGES; i++) {
        int alone = !strcmp(PAGES[i]->area, PAGES[i]->name);   /* an area that is one page */
        int was_alone = i > 0 && !strcmp(PAGES[i - 1]->area, PAGES[i - 1]->name);
        if (alone) {                    /* those together at the end, one space above them all */
            if (!was_alone && i > 0)
                sx_sidebar_heading(s.sidebar, "");
            area = PAGES[i]->area;
        } else if (strcmp(PAGES[i]->area, area)) {
            area = PAGES[i]->area;
            sx_sidebar_heading(s.sidebar, small(_(area)));
        }
        sx_sidebar_item(s.sidebar, small(_(PAGES[i]->name)), i);
        if (uses_column(PAGES[i]) || !strcmp(PAGES[i]->id, "doc"))
            sx_sidebar_item_sub(s.sidebar, i, 1);
    }
    sx_widget_on_change(s.sidebar, on_page, &s);
    {
        char v[64];
        snprintf(v, sizeof v, "slynx %s", sx_version()->version);
        s.version = sx_label_new(s.win, v, SX_LABEL_SMALL);
    }
    s.alert = alert_new(s.win);
    s.alert->visible = 0;
    s.title = sx_label_new(s.win, "", SX_LABEL_HEADING);
    s.status = sx_label_new(s.win, "", SX_LABEL_DIM);
    s.revert = sx_button_new(s.win, _("Revert"), SX_BUTTON_NORMAL);
    s.apply = sx_button_new(s.win, _("Apply"), SX_BUTTON_ACCENT);
    sx_widget_on_change(s.revert, on_revert, &s);
    sx_widget_on_change(s.apply, on_apply, &s);
    s.stop_all = sx_button_new(s.win, _("Stop all"), SX_BUTTON_NORMAL);
    sx_widget_tip(s.stop_all, _("Stop model + helpers"));
    sx_widget_on_change(s.stop_all, on_stop_all, &s);
    s.stop_all->visible = 0;
    s.scroll = sx_scroll_new(s.win);
    s.side_scroll = sx_scroll_new(s.win);
    s.col_scroll = sx_scroll_new(s.win);
    s.win->layout = layout;
    s.go = XInternAtom(app->dpy, "SLYNXSYS_GO", False);
    s.win->on_xevent = on_xevent;
    s.win->on_close = on_close;
    s.win->on_key = on_key;
    XSetSelectionOwner(app->dpy, running, s.win->win, CurrentTime);
    SYS = &s;
    open_page(&s, start);
    const char *said = getenv("SLYNXSYS_SAID");     /* sys_restart: in the language just saved */
    if (said && !strcmp(said, "language"))
        sys_status(_("Saved. Programs you open from now on speak the new language; open ones after a restart."));
    unsetenv("SLYNXSYS_SAID");
    sx_window_focus(s.win, s.sidebar);
    sx_main(app);
    sx_close(app);
    return 0;
}
